// Rain — one lane (MIT License).

#include "rain/dsp/lane.h"

#include <cstring>

#include "poly4/config.h"

namespace rain {

using namespace poly4;

// Overcast's loudness tables: every held engine measured on a 9 x 9 grid of
// TIMBRE x CHARACTER and corrected to the same RMS.
#include "poly4/dsp/engine_trim.inc"

// DX7 gain staging as in Overcast (poly4/dsp/synth.cc): part of the make-up
// gain before the Juno filter, 18 dB after it, so the filter's saturator sees
// the DX7 well below where the held engines drive it.
const float kDxTrimDb = 13.59f - 18.0f;
const float kDxPostFilterGain = 7.9433f;  // +18 dB
const float kCutoffMin = 250.0f;
const float kCutoffMax = 14400.0f;

void Lane::Init(float* fx_buffer, const fm::Algorithms<6>* algorithms) {
  fx_buffer_ = fx_buffer;
  memset(fx_buffer_, 0, sizeof(float) * kEnsembleBufferSize);
  mono_filter_.Init();
  strings_.Init(fx_buffer_);
  organ_.Init(fx_buffer_);
  choir_.Init(fx_buffer_);
  fm_.Init(fx_buffer_);
  dx_.Init(algorithms);
  sound_ = -1;
  fade_ = 0.0f;
  trim_ = -1.0f;
  post_gain_ = 1.0f;
  age_ = 0;
  latest_envelope_ = 0.0f;
  latest_voice_ = 0;
  pan_l_ = pan_r_ = -1.0f;
  for (int v = 0; v < kLaneVoices; ++v) {
    Voice& voice = voice_[v];
    voice.stage = VOICE_IDLE;
    voice.envelope = 0.0f;
    voice.gain = 0.0f;
    voice.note = 60.0f;
    voice.pan = 0.0f;
    voice.velocity = 1.0f;
    voice.gate = 0;
    voice.strike = false;
    voice.age = 0;
    voice.waiting.on = false;
    voice.steal_step = 0.0f;
  }
}

void Lane::StartVoice(Voice* v, const NoteEvent& e) {
  v->stage = VOICE_ATTACK;
  v->note = e.note;
  v->pan = e.pan;
  v->velocity = e.velocity;
  v->gate = e.gate;
  v->strike = true;
  v->age = ++age_;
  v->waiting.on = false;
  latest_voice_ = static_cast<int>(v - voice_);
}

void Lane::NoteOn(const NoteEvent& e) {
  if (!e.on) return;
  // An idle voice if there is one, else the quietest (usually the oldest,
  // releasing).
  Voice* best = NULL;
  for (int v = 0; v < kLaneVoices; ++v) {
    if (voice_[v].stage == VOICE_IDLE) {
      best = &voice_[v];
      break;
    }
  }
  if (!best) {
    best = &voice_[0];
    for (int v = 1; v < kLaneVoices; ++v) {
      float a = voice_[v].stage == VOICE_STEAL ? -1.0f : voice_[v].envelope;
      float b = best->stage == VOICE_STEAL ? -1.0f : best->envelope;
      if (a < b || (a == b && voice_[v].age < best->age)) best = &voice_[v];
    }
  }
  if (best->stage == VOICE_IDLE || best->envelope < kLaneSilent) {
    StartVoice(best, e);
    return;
  }
  // A held engine still sounding plays the new note legato: the pitch moves,
  // the envelope rises again from where it is (no gap in a pad line; the
  // oscillators run on, so nothing clicks).
  if (!IsDxSound(sound_) && best->stage != VOICE_STEAL) {
    float envelope = best->envelope;
    StartVoice(best, e);
    best->envelope = envelope;
    return;
  }
  // Still sounding: fade it out over a few milliseconds, then play.
  if (best->stage != VOICE_STEAL) {
    best->stage = VOICE_STEAL;
    best->steal_step = best->envelope * static_cast<float>(kBlockSize) /
        (kStealFade * kSampleRate);
  }
  best->waiting = e;
  best->gate = 0;
}

void Lane::SwitchSound(int sound) {
  sound_ = sound;
  // The engines share one ensemble / rotary buffer: start it from silence.
  memset(fx_buffer_, 0, sizeof(float) * kEnsembleBufferSize);
  trim_ = -1.0f;
}

float Lane::TrimDb(const LaneSoundParams& p) const {
  if (IsDxSound(sound_)) return kDxTrimDb;
  float x = p.timbre * 8.0f;
  float y = p.character * 8.0f;
  CONSTRAIN(x, 0.0f, 8.0f);
  CONSTRAIN(y, 0.0f, 8.0f);
  int xi = static_cast<int>(x);
  int yi = static_cast<int>(y);
  if (xi > 7) xi = 7;
  if (yi > 7) yi = 7;
  float xf = x - static_cast<float>(xi);
  float yf = y - static_cast<float>(yi);
  const float (*t)[9] = kEngineTrimDb[sound_];  // SOUND_STRINGS.. = ENGINE_*
  float a = t[yi][xi] + (t[yi][xi + 1] - t[yi][xi]) * xf;
  float b = t[yi + 1][xi] + (t[yi + 1][xi + 1] - t[yi + 1][xi]) * xf;
  return a + (b - a) * yf;
}

bool Lane::Shed() {
  bool shed = false;
  for (int v = 0; v < kLaneVoices; ++v) {
    Voice& voice = voice_[v];
    if (voice.stage == VOICE_IDLE || voice.stage == VOICE_STEAL) continue;
    voice.stage = VOICE_STEAL;
    voice.steal_step = voice.envelope * static_cast<float>(kBlockSize) /
        (kStealFade * kSampleRate);
    voice.waiting.on = false;
    voice.gate = 0;
    shed = true;
  }
  return shed;
}

float Lane::SheddableLevel() const {
  float level = kNothingToShed;
  for (int v = 0; v < kLaneVoices; ++v) {
    const Voice& voice = voice_[v];
    if (voice.stage == VOICE_IDLE || voice.stage == VOICE_STEAL) continue;
    // Releasing voices go first.
    float l = voice.envelope + (voice.stage == VOICE_RELEASE ? 0.0f : 1.0f);
    if (l < level) level = l;
  }
  return level;
}

void Lane::Render(const LaneSoundParams& p, StereoFrame* out, size_t size) {
  int requested = p.sound;
  CONSTRAIN(requested, 0, SOUND_LAST - 1);
  if (sound_ < 0) SwitchSound(requested);

  bool idle = true;
  for (int v = 0; v < kLaneVoices; ++v) {
    if (voice_[v].stage != VOICE_IDLE || voice_[v].gain > 0.0f ||
        voice_[v].waiting.on) {
      idle = false;
    }
  }
  if (idle) {
    // Nothing sounds: the lane costs nothing (a sound change happens now).
    if (requested != sound_) {
      SwitchSound(requested);
      fade_ = 1.0f;
    }
    latest_envelope_ = 0.0f;
    pan_l_ = pan_r_ = -1.0f;
    return;
  }

  // Note envelopes, at block rate.
  const float block = static_cast<float>(size);
  float attack_s = ExpMap(p.attack, kAttackMin, kAttackMax);
  float release_s = ExpMap(p.release, kReleaseMin, kReleaseMax);
  float attack_step = block / (attack_s * kSampleRate);
  // -60 dB over the release time.
  float release_coefficient = FastExp2(-9.9658f * block / (release_s * kSampleRate));

  const bool dx = IsDxSound(sound_);
  lane::LaneRender r;
  const float inverse_size = 1.0f / block;
  float pan = 0.0f;
  for (int v = 0; v < kLaneVoices; ++v) {
    Voice& voice = voice_[v];
    float e = voice.envelope;
    switch (voice.stage) {
      case VOICE_ATTACK:
        e += attack_step;
        if (e >= 1.0f) {
          e = 1.0f;
          voice.stage = voice.gate > 0 ? VOICE_SUSTAIN : VOICE_RELEASE;
        }
        break;
      case VOICE_SUSTAIN:
        if (voice.gate <= 0) voice.stage = VOICE_RELEASE;
        break;
      case VOICE_RELEASE:
        e *= release_coefficient;
        if (e < 1.0e-3f) {  // -60 dB: done
          e = 0.0f;
          voice.stage = VOICE_IDLE;
        }
        break;
      case VOICE_STEAL:
        e -= voice.steal_step;
        if (e <= 0.0f) {
          e = 0.0f;
          voice.stage = VOICE_IDLE;
        }
        break;
      default:
        break;
    }
    voice.envelope = e;
    if (voice.gate > 0) --voice.gate;

    // Velocity: up to -8 dB of level for the softest notes.
    float target = e * (0.4f + 0.6f * voice.velocity);
    r.gain[v] = voice.gain;
    r.gain_increment[v] = (target - voice.gain) * inverse_size;
    voice.gain = target;
    r.frequency[v] = MidiToHz(voice.note);
    // Mono until after the filter: panned below.
    r.pan_l[v] = r.pan_r[v] = 1.0f;
    r.note[v] = voice.note;
    r.strike[v] = voice.strike;
    voice.strike = false;
    // The DX7 key stays down while the note sounds: the lane's attack and
    // release shape it, the patch's envelopes play inside them.
    r.gate[v] = voice.stage == VOICE_ATTACK || voice.stage == VOICE_SUSTAIN ||
        (voice.stage == VOICE_RELEASE && e > kLaneSilent);
    r.velocity[v] = kDxVelocity * (0.55f + 0.45f * voice.velocity);

    if (voice.stage == VOICE_IDLE && voice.waiting.on) {
      StartVoice(&voice, voice.waiting);
    }
  }
  const Voice& latest = voice_[latest_voice_];
  latest_envelope_ = latest.envelope;
  pan = latest.pan;
  r.envelope = latest_envelope_;
  r.timbre = p.timbre;
  r.character = p.character;
  r.bank = DxBank(dx ? DxBankIndex(sound_) : 0);
  r.wave = STRINGS_WAVE_SAW;

  // Sound changes while notes sound: fade out (12 ms), switch, fade in.
  const float kFadeStep = block / (0.012f * kSampleRate);
  float fade_start = fade_;
  if (requested != sound_) {
    fade_ -= kFadeStep;
    if (fade_ <= 0.0f) {
      fade_ = 0.0f;
      SwitchSound(requested);
    }
  } else {
    fade_ += kFadeStep;
    if (fade_ > 1.0f) fade_ = 1.0f;
  }

  float trim_target = FastExp2(0.16609640f * TrimDb(p));
  if (trim_ < 0.0f) trim_ = trim_target;
  float cutoff = ExpMap(p.cutoff, kCutoffMin, kCutoffMax);
  if (p.filter_env > 0.0f) {
    cutoff *= FastExp2(3.0f * p.filter_env * latest_envelope_);
    if (cutoff > kCutoffMax) cutoff = kCutoffMax;
  }
  // Pre-filter level (trim x sound fade) and post-filter level (the DX7's
  // make-up gain), both ramped across the block.
  float pre = trim_ * fade_start;
  float pre_end = trim_target * fade_;
  float pre_step = (pre_end - pre) * inverse_size;
  trim_ = trim_target;
  float post_target = dx ? kDxPostFilterGain : 1.0f;
  float post = post_gain_;
  float post_step = (post_target - post_gain_) * inverse_size;
  post_gain_ = post_target;

  // Pan: constant power, ramped across the block (a legato note can move).
  float angle = (pan + 1.0f) * 0.125f;
  const float pan_l_end = SineF(angle + 0.25f);
  const float pan_r_end = SineF(angle);
  if (pan_l_ < 0.0f) {
    pan_l_ = pan_l_end;
    pan_r_ = pan_r_end;
  }
  float pan_l = pan_l_;
  float pan_r = pan_r_;
  const float pan_l_step = (pan_l_end - pan_l_) * inverse_size;
  const float pan_r_step = (pan_r_end - pan_r_) * inverse_size;
  pan_l_ = pan_l_end;
  pan_r_ = pan_r_end;

  if (dx) {
    dx_.Render(r, mono_, size);
    for (size_t n = 0; n < size; ++n) {
      mono_[n] *= pre;
      pre += pre_step;
    }
    mono_filter_.Process(mono_, size, cutoff);
    for (size_t n = 0; n < size; ++n) {
      float s = mono_[n] * post;
      post += post_step;
      pan_l += pan_l_step;
      pan_r += pan_r_step;
      out[n].l += s * pan_l;
      out[n].r += s * pan_r;
    }
    return;
  }

  // Held engines: the voice renders mono (both channels alike), the filter
  // runs on one channel, then the voice is panned and the engine's ensemble
  // (or rotary) adds its stereo, fed as the engine feeds it.
  float feed;
  switch (sound_) {
    case SOUND_STRINGS:
      strings_.Render(r, buffer_, mono_, size);
      feed = 0.5f / (1.0f - 0.35f * p.character);
      break;
    case SOUND_ORGAN:
      organ_.Render(r, buffer_, mono_, size);
      feed = 0.7f;
      break;
    case SOUND_CHOIR:
      choir_.Render(r, buffer_, mono_, size);
      feed = 1.0f;
      break;
    default:
      fm_.Render(r, buffer_, mono_, size);
      feed = 0.5f;
      break;
  }
  for (size_t n = 0; n < size; ++n) {
    mono_[n] = buffer_[n].l * pre;
    pre += pre_step;
  }
  mono_filter_.Process(mono_, size, cutoff);
  for (size_t n = 0; n < size; ++n) {
    float s = mono_[n];
    pan_l += pan_l_step;
    pan_r += pan_r_step;
    buffer_[n].l = s * pan_l;
    buffer_[n].r = s * pan_r;
    mono_[n] = s * feed;
  }
  switch (sound_) {
    case SOUND_STRINGS: strings_.PostProcess(mono_, buffer_, size); break;
    case SOUND_ORGAN: organ_.PostProcess(mono_, buffer_, size); break;
    case SOUND_CHOIR: choir_.PostProcess(mono_, buffer_, size); break;
    default: fm_.PostProcess(mono_, buffer_, size); break;
  }
  for (size_t n = 0; n < size; ++n) {
    out[n].l += buffer_[n].l * post;
    out[n].r += buffer_[n].r * post;
    post += post_step;
  }
}

}  // namespace rain
