// Poly-4 — 4-voice chord synthesizer (MIT License).

#include "poly4/dsp/synth.h"

#include <algorithm>

#include "stmlib/utils/random.h"

namespace poly4 {

using namespace stmlib;

// Loudness equalization: every engine is measured on a 9 x 9 grid of TIMBRE
// x CHARACTER (poly4/test/engine_test.cc --calibrate) and corrected to the
// same RMS, so no knob setting is louder than another.
#include "poly4/dsp/engine_trim.inc"

// DX7: 13.59 dB of make-up gain in all (each built-in voice also has its own
// level, kDxVoiceTrim). Struck FM chords peak 10 dB over their RMS, so 18 dB
// of it is applied after the Juno filter: its input saturator (drive 0.35,
// the v0.9 engines' character) then only sees the DX7 9 dB below where the
// other engines drive it, and the DX7 stays clean (headroom_test).
const float kDxTrimDb = 13.59f - 18.0f;
const float kDxPostFilterGain = 7.9433f;  // +18 dB

static inline float EngineTrimDb(int engine, float timbre, float character) {
  if (engine == ENGINE_DX) {
    return kDxTrimDb;
  }
  float x = timbre * 8.0f;
  float y = character * 8.0f;
  CONSTRAIN(x, 0.0f, 8.0f);
  CONSTRAIN(y, 0.0f, 8.0f);
  int xi = static_cast<int>(x);
  int yi = static_cast<int>(y);
  if (xi > 7) xi = 7;
  if (yi > 7) yi = 7;
  float xf = x - static_cast<float>(xi);
  float yf = y - static_cast<float>(yi);
  const float (*t)[9] = kEngineTrimDb[engine];
  float a = t[yi][xi] + (t[yi][xi + 1] - t[yi][xi]) * xf;
  float b = t[yi + 1][xi] + (t[yi + 1][xi + 1] - t[yi + 1][xi]) * xf;
  return a + (b - a) * yf;
}

// The 24 permutations of 4 voices, for voice leading.
static const uint8_t kPermutations[24][4] = {
  {0,1,2,3},{0,1,3,2},{0,2,1,3},{0,2,3,1},{0,3,1,2},{0,3,2,1},
  {1,0,2,3},{1,0,3,2},{1,2,0,3},{1,2,3,0},{1,3,0,2},{1,3,2,0},
  {2,0,1,3},{2,0,3,1},{2,1,0,3},{2,1,3,0},{2,3,0,1},{2,3,1,0},
  {3,0,1,2},{3,0,2,1},{3,1,0,2},{3,1,2,0},{3,2,0,1},{3,2,1,0},
};

static const float kStaticDetune[kNumVoices] = { -0.03f, 0.02f, -0.015f, 0.035f };
static const float kPan[kNumVoices] = { -0.85f, -0.28f, 0.28f, 0.85f };

// The DX7 algorithm table (3 KB) lives in CCM on the module.
#ifdef TEST
static fm::Algorithms<6> dx_algorithms;
#else
static fm::Algorithms<6> dx_algorithms __attribute__((section(".ccmdata")));
#endif

void Synth::Init(float* ensemble_buffer, float* rotary_buffer) {
  InitSineTable();
  dx_algorithms.Init();
  dx_.Init(&dx_algorithms);
  strings_.Init(ensemble_buffer);
  organ_.Init(rotary_buffer);
  choir_.Init(ensemble_buffer);
  fm_.Init(ensemble_buffer);
  envelope_.Init();
  filter_.Init();
  engine_ = 0;
  engine_fade_ = 0.0f;
  trim_ = -1.0f;
  trim_enabled_ = true;
  initialized_chord_ = false;
  deterministic_ = false;
  solo_voice_ = -1;
  struck_ = false;
  last_engine_ = -1;
  previous_drone_ = false;
  gate_hold_ = 0;
  for (int v = 0; v < kNumVoices; ++v) {
    strike_pending_[v] = false;
    strum_countdown_[v] = -1;
    last_strike_[v] = false;
    held_note_[v] = 48.0f;
  }
  slot_change_release_ = false;
  post_gain_ = 1.0f;
  for (int v = 0; v < kNumVoices; ++v) {
    target_[v] = pitch_[v] = 48.0f;
    voice_gain_[v] = 1.0f;
    voice_stage_[v] = VOICE_STEADY;
    drift_value_[v] = drift_target_[v] = 0.0f;
    drift_counter_[v] = 0;
  }
}

/* static */
void Synth::ComputeChord(const SynthParams& p, const Config& config,
                         float* notes) {
  int table = p.table & 3;
  int chord = p.chord;
  CONSTRAIN(chord, 0, kNumChords - 1);
  const int16_t* c = config.chord_table[table][chord];
  float t[kNumVoices];
  for (int i = 0; i < kNumVoices; ++i) {
    t[i] = static_cast<float>(c[i]) * 0.01f;
  }
  std::sort(&t[0], &t[kNumVoices]);
  float v[kNumVoices];
  switch (p.voicing) {
    case VOICING_INVERSION_1:
      v[0] = t[1]; v[1] = t[2]; v[2] = t[3]; v[3] = t[0] + 12.0f;
      break;
    case VOICING_INVERSION_2:
      v[0] = t[2]; v[1] = t[3]; v[2] = t[0] + 12.0f; v[3] = t[1] + 12.0f;
      break;
    case VOICING_INVERSION_3:
      v[0] = t[3]; v[1] = t[0] + 12.0f; v[2] = t[1] + 12.0f; v[3] = t[2] + 12.0f;
      break;
    case VOICING_DROP_2:
      v[0] = t[2] - 12.0f; v[1] = t[0]; v[2] = t[1]; v[3] = t[3];
      break;
    case VOICING_OPEN:
      v[0] = t[0]; v[1] = t[2]; v[2] = t[1] + 12.0f; v[3] = t[3] + 12.0f;
      break;
    case VOICING_WIDE:
      v[0] = t[0] - 12.0f; v[1] = t[2]; v[2] = t[1] + 12.0f; v[3] = t[3] + 12.0f;
      break;
    case VOICING_BASS:
      v[0] = t[0] - 12.0f; v[1] = t[1]; v[2] = t[2]; v[3] = t[3];
      break;
    default:
      v[0] = t[0]; v[1] = t[1]; v[2] = t[2]; v[3] = t[3];
      break;
  }
  for (int i = 0; i < kNumVoices; ++i) {
    float note = p.root + v[i];
    CONSTRAIN(note, 0.0f, 120.0f);
    notes[i] = note;
  }
}

void Synth::UpdatePitches(const SynthParams& p, const Config& config,
                          float attack_seconds, size_t size) {
  float notes[kNumVoices];
  ComputeChord(p, config, notes);

  if (!initialized_chord_) {
    std::sort(&notes[0], &notes[kNumVoices]);
    for (int v = 0; v < kNumVoices; ++v) {
      target_[v] = pitch_[v] = notes[v];
      voice_gain_[v] = 1.0f;
      voice_stage_[v] = VOICE_STEADY;
    }
    initialized_chord_ = true;
  } else {
    // Voice leading: each voice moves to the closest tone of the new chord,
    // so shared notes keep sounding on the same voice.
    float best_cost = 1e9f;
    int best = 0;
    for (int k = 0; k < 24; ++k) {
      float cost = 0.0f;
      for (int v = 0; v < kNumVoices; ++v) {
        cost += fabsf(notes[kPermutations[k][v]] - target_[v]);
      }
      if (cost < best_cost - 1e-4f) {
        best_cost = cost;
        best = k;
      }
    }
    for (int v = 0; v < kNumVoices; ++v) {
      target_[v] = notes[kPermutations[best][v]];
    }
  }

  // Note changes without glide: a voice whose note changed fades out
  // (25 ms), changes pitch while silent, then swells back in over the attack
  // time, with or without a trigger, so every new note follows the attack.
  // (A trigger re-attacks the shared envelope from where it is, so without
  // this a new note would jump in at whatever level the envelope had.) Only
  // when the envelope is silent does a trigger set the new notes at once:
  // the envelope's own attack then brings them in. Tiny changes (unquantized
  // CV) are followed directly.
  float block_time = static_cast<float>(size) / kSampleRate;
  float swell_step = block_time / attack_seconds;
  // Glide (v0.9): with GLIDE up, changed voices slide to their new notes
  // (exponential portamento reaching 95% in the glide time), always, instead
  // of fading out and swelling back in. Voices already fading or swelling
  // finish that first.
  float glide_coefficient = 0.0f;
  if (p.glide >= kGlideOffBelow) {
    float glide_seconds = ExpMap(p.glide, kGlideMin, kGlideMax);
    // 1 - e^(-3 t / T), with e^x = 2^(x / ln 2).
    glide_coefficient = 1.0f - FastExp2(-4.3281f * block_time / glide_seconds);
  }
  // Struck engines (v1.0) always snap on a trigger: the strike itself is
  // the attack, so there is nothing to fade.
  // A struck engine also snaps when a drone starts (FREEZE held, or switching
  // to a drone slot): it strikes the new chord once, not the old one and then
  // each changed note again.
  bool drone_start = struck_ && p.drone &&
      (!previous_drone_ || engine_ != last_engine_ || p.slot_changed);
  bool snap = (p.trigger || drone_start) &&
      (envelope_.value() < kSilentLevel || struck_) && glide_coefficient == 0.0f;
  for (int v = 0; v < kNumVoices; ++v) {
    float difference = fabsf(target_[v] - pitch_[v]);
    if (glide_coefficient > 0.0f && voice_stage_[v] == VOICE_STEADY) {
      if (difference < 0.001f) {
        pitch_[v] = target_[v];
      } else {
        pitch_[v] += (target_[v] - pitch_[v]) * glide_coefficient;
      }
      continue;
    }
    if (snap) {
      pitch_[v] = target_[v];
      voice_gain_[v] = 1.0f;
      voice_stage_[v] = VOICE_STEADY;
      continue;
    }
    if (difference > 1e-4f && voice_stage_[v] != VOICE_FADE_OUT) {
      if (difference < kVoiceFollowRange && voice_stage_[v] == VOICE_STEADY) {
        pitch_[v] = target_[v];
      } else {
        voice_stage_[v] = VOICE_FADE_OUT;
      }
    }
    if (voice_stage_[v] == VOICE_SWELL) {
      voice_gain_[v] += swell_step;
      if (voice_gain_[v] >= 1.0f) {
        voice_gain_[v] = 1.0f;
        voice_stage_[v] = VOICE_STEADY;
      }
    }
  }

  // Analog drift: slow random walk per voice.
  for (int v = 0; v < kNumVoices; ++v) {
    if (deterministic_) {
      drift_value_[v] = 0.0f;
      continue;
    }
    if (--drift_counter_[v] <= 0) {
      drift_counter_[v] = 700 + static_cast<int32_t>(Random::GetWord() % 900);
      drift_target_[v] = Random::GetFloat() * 2.0f - 1.0f;
    }
    drift_value_[v] += 0.002f * (drift_target_[v] - drift_value_[v]);
  }
}

void Synth::RenderEngine(int engine, const VoiceRender& r, StereoFrame* out,
                         float* mono, size_t size) {
  switch (engine) {
    case ENGINE_ORGAN: organ_.Render(r, out, mono, size); break;
    case ENGINE_CHOIR: choir_.Render(r, out, mono, size); break;
    case ENGINE_FM: fm_.Render(r, out, mono, size); break;
    case ENGINE_DX: dx_.Render(r, out, mono, size); break;
    default: strings_.Render(r, out, mono, size); break;
  }
}

void Synth::Render(const SynthParams& p, const Config& config,
                   StereoFrame* out, size_t size) {
  float attack_seconds = ExpMap(p.attack, 0.005f, 10.0f);
  float release_seconds = ExpMap(p.release, 0.05f, 10.0f);
  float gain_start[kNumVoices];
  for (int v = 0; v < kNumVoices; ++v) gain_start[v] = voice_gain_[v];
  struck_ = IsStruckEngine(engine_);
  UpdatePitches(p, config, attack_seconds, size);

  // Envelope. Switching to a triggered slot ends the note: a 30 ms release,
  // then silence until a trigger or a chord change (v1.0).
  if (p.slot_changed && !p.drone) {
    slot_change_release_ = true;
    envelope_.Release();
  }
  if (p.trigger || p.drone) {
    slot_change_release_ = false;
  }
  if (slot_change_release_) {
    release_seconds = kSlotChangeRelease;
  }
  envelope_.Configure(attack_seconds, release_seconds);
  if (p.drone) {
    envelope_.set_gate(true);
  } else {
    if (p.trigger) envelope_.Trigger();
    envelope_.set_gate(p.gate);
  }

  // Engine switching with a short fade out / fade in.
  int requested = p.engine;
  CONSTRAIN(requested, 0, ENGINE_LAST - 1);

  VoiceRender r;
  float drift_depth = deterministic_ ? 0.0f : p.drift;
  float inverse_size = 1.0f / static_cast<float>(size);
  // Fade-out before a note change: 25 ms, shorter with a short attack (down
  // to 3 ms) so fast sequenced lines stay tight.
  float fade_time = attack_seconds;
  CONSTRAIN(fade_time, kVoiceMinFadeOutTime, kVoiceFadeOutTime);
  float fade_step = static_cast<float>(size) / (fade_time * kSampleRate);
  bool switch_pitch[kNumVoices];
  for (int v = 0; v < kNumVoices; ++v) {
    // Fading voices keep their old pitch until they are silent.
    switch_pitch[v] = false;
    float start = gain_start[v];
    float end = voice_gain_[v];
    if (voice_stage_[v] == VOICE_FADE_OUT) {
      end = start - fade_step;
      if (end <= 0.0f) {
        end = 0.0f;
        switch_pitch[v] = true;
      }
      voice_gain_[v] = end;
    }
    if (solo_voice_ >= 0 && v != solo_voice_) {
      start = end = 0.0f;  // test hook
    }
    r.gain[v] = start;
    r.gain_increment[v] = (end - start) * inverse_size;

    float note = pitch_[v] + drift_depth * (0.12f * drift_value_[v] + kStaticDetune[v]);
    r.frequency[v] = MidiToHz(note);
    float pan = kPan[v] * p.spread;
    // Constant power pan.
    float angle = (pan + 1.0f) * 0.125f;  // 0..0.25 cycle
    r.pan_l[v] = SineF(angle + 0.25f);
    r.pan_r[v] = SineF(angle);
  }
  r.timbre = p.timbre;
  r.character = p.character;
  r.envelope = envelope_.value();

  // Struck engines: note-ons. A trigger strikes every voice (strummed low
  // to high if the slot has a strum); so does a drone starting (FREEZE held,
  // or switching to a drone slot). A voice whose note changed strikes once
  // its pitch has switched. Switching to a triggered slot strikes nothing.
  bool strike_all = struck_ && (p.trigger ||
      (p.drone && (!previous_drone_ || engine_ != last_engine_ || p.slot_changed)));
  previous_drone_ = p.drone;
  last_engine_ = engine_;
  if (strike_all) {
    float strum = p.strum;
    CONSTRAIN(strum, 0.0f, 1.0f);
    int32_t step = RoundToInt(strum * kStrumMaxMs * kSampleRate /
                              (1000.0f * static_cast<float>(kBlockSize)));
    for (int v = 0; v < kNumVoices; ++v) {
      int32_t rank = 0;  // how many voices sound lower
      for (int w = 0; w < kNumVoices; ++w) {
        if (target_[w] < target_[v] || (target_[w] == target_[v] && w < v)) {
          ++rank;
        }
      }
      strum_countdown_[v] = rank * step;
      strike_pending_[v] = false;
    }
  }
  bool any_strike = false;
  for (int v = 0; v < kNumVoices; ++v) {
    bool strike = false;
    if (struck_ && strike_pending_[v]) {
      strike = true;
    }
    strike_pending_[v] = false;
    if (strum_countdown_[v] >= 0) {
      if (strum_countdown_[v] == 0) strike = struck_;
      --strum_countdown_[v];
    }
    r.strike[v] = strike;
    last_strike_[v] = strike;
    any_strike = any_strike || strike;
    float note = pitch_[v] + drift_depth * (0.12f * drift_value_[v] + kStaticDetune[v]);
    // A string still waiting for its strum keeps ringing on its old note.
    if (strum_countdown_[v] >= 0) {
      note = held_note_[v];
    }
    held_note_[v] = note;
    r.note[v] = note;
  }
  if (any_strike) {
    gate_hold_ = kStruckMinGateBlocks;
  }
  // The DX7 key stays down until the slot's envelope has released (to
  // -34 dB): the patch's own envelopes play their attack and decay, and the
  // slot's attack and release shape the note, however short the trigger
  // (beta 4 released the key after 150 ms, which made RELEASE do nothing).
  EnvelopeStage stage = envelope_.stage();
  r.gate = p.drone || stage == ENV_STAGE_ATTACK || stage == ENV_STAGE_SUSTAIN ||
      (stage == ENV_STAGE_RELEASE && envelope_.value() > kSilentLevel) ||
      gate_hold_ > 0;
  if (gate_hold_ > 0) --gate_hold_;
  r.bank = p.bank ? p.bank : kDxBuiltInBanks[0];
  r.wave = p.wave;

  RenderEngine(engine_, r, out, mono_, size);

  for (int v = 0; v < kNumVoices; ++v) {
    if (switch_pitch[v]) {
      pitch_[v] = target_[v];
      voice_stage_[v] = VOICE_SWELL;
      // Struck engines play the new note, if the slot is sounding (a silent
      // triggered slot waits for its trigger: switching to it strikes
      // nothing).
      strike_pending_[v] = p.drone || envelope_.value() > kSilentLevel;
    }
  }

  float trim_target = trim_enabled_
      ? FastExp2(0.16609640f * EngineTrimDb(engine_, p.timbre, p.character))
      : 1.0f;
  if (trim_ < 0.0f) trim_ = trim_target;
  float trim = trim_;
  float trim_step = (trim_target - trim_) / static_cast<float>(size);
  trim_ = trim_target;
  const float kFadeStep = 1.0f / (0.012f * kSampleRate);
  for (size_t n = 0; n < size; ++n) {
    if (requested != engine_) {
      engine_fade_ -= kFadeStep;
    } else {
      engine_fade_ += kFadeStep;
    }
    CONSTRAIN(engine_fade_, 0.0f, 1.0f);
    trim += trim_step;
    float gain = envelope_.Next() * trim * engine_fade_;
    out[n].l *= gain;
    out[n].r *= gain;
  }
  if (requested != engine_ && engine_fade_ <= 0.0f) {
    engine_ = requested;
    trim_ = -1.0f;  // the new engine starts silent: no ramp needed
  }

  // Juno-style filter, with optional envelope modulation. The range starts
  // at 250 Hz: fully closed is dark, never silent.
  float cutoff = ExpMap(p.cutoff, kCutoffMin, kCutoffMax);
  if (p.env_filter > 0.0f) {
    cutoff *= FastExp2(2.0f * p.env_filter * envelope_.value());
  }
  filter_.Process(out, size, cutoff);

  // DX7: the rest of the level, after the filter (ramped over the block when
  // the engine changes; the switch itself happens at silence).
  float post_target = engine_ == ENGINE_DX ? kDxPostFilterGain : 1.0f;
  if (post_gain_ != post_target || post_target != 1.0f) {
    float g = post_gain_;
    float g_step = (post_target - post_gain_) / static_cast<float>(size);
    for (size_t n = 0; n < size; ++n) {
      g += g_step;
      out[n].l *= g;
      out[n].r *= g;
    }
    post_gain_ = post_target;
  }
}

}  // namespace poly4
