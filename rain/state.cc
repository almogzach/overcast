// Rain — panel state, factory sound and the saved record (MIT License).

#include "rain/state.h"

#include <cmath>
#include <cstring>

namespace rain {

static inline float LogRatio(float x, float min, float max) {
  float v = logf(x / min) / logf(max / min);
  return v < 0.0f ? 0.0f : (v > 1.0f ? 1.0f : v);
}

float AttackValue(float seconds) { return LogRatio(seconds, 0.001f, 8.0f); }
float ReleaseValue(float seconds) { return LogRatio(seconds, 0.03f, 12.0f); }

// The factory sound: an electric piano and a vibraphone over a slow string
// bass and a sparse choir, C dorian at PITCH noon, through a long plate and
// a dotted delay.
void DefaultState(State* s) {
  struct LaneDefault {
    int sound;
    int voice;          // DX7 voice (TIMBRE), -1 = timbre below
    float timbre;
    float character;
    float density;
    float range;
    float cutoff;
    int rate;           // index: 1 = /8, 3 = /4, 6 = x1, 8 = x2
    int register_;      // index: 2 = no shift
    float attack;       // seconds
    float release;
  };
  static const LaneDefault kLanes[kNumLanes] = {
    // Electric piano (VIC RHODES), every tick, around C3.
    { SOUND_DX_EP, 22, 0.0f, 0.5f, 0.42f, 0.5f, 0.8f, 6, 1, 0.002f, 1.6f },
    // Vibraphone (VIBE 1), twice per tick, sparse, around C4. (Higher up,
    // bright DX7 voices turn harsh: lower CUTOFF there.)
    { SOUND_DX_KEYS_PERC, 18, 0.0f, 0.45f, 0.22f, 0.55f, 0.85f, 8, 2, 0.001f, 2.6f },
    // Strings, slow bass line around C2.
    { SOUND_STRINGS, -1, 0.35f, 0.6f, 0.62f, 0.2f, 0.5f, 3, 0, 0.4f, 3.0f },
    // Choir, very sparse, around C3.
    { SOUND_CHOIR, -1, 0.3f, 0.35f, 0.5f, 0.35f, 0.75f, 1, 1, 1.5f, 5.0f },
  };
  for (int l = 0; l < kNumLanes; ++l) {
    const LaneDefault& d = kLanes[l];
    float* v = s->lane[l];
    v[LANE_DENSITY] = d.density;
    v[LANE_RANGE] = d.range;
    v[LANE_CUTOFF] = d.cutoff;
    v[LANE_TIMBRE] = d.voice >= 0 ? StepValue(d.voice, 32) : d.timbre;
    v[LANE_CHARACTER] = d.character;
    v[LANE_RATE] = StepValue(d.rate, kNumRates);
    v[LANE_REGISTER] = StepValue(d.register_, kNumRegisters);
    v[LANE_ATTACK] = AttackValue(d.attack);
    v[LANE_RELEASE] = ReleaseValue(d.release);
    v[LANE_SOUND] = StepValue(d.sound, SOUND_LAST);
  }
  float* g = s->global;
  g[G_SCALE] = StepValue(1, kNumScales);     // Dorian
  g[G_LOCK] = 0.3f;                          // some repetition
  g[G_STEPS] = 0.35f;                        // six of the seven notes
  g[G_LENGTH] = StepValue(7, kNumLengths);   // 8 steps
  g[G_JITTER] = 0.15f;
  g[G_TEMPO] = 0.5f;                         // 73 BPM (8th-note ticks)
  g[G_DYNAMICS] = 0.45f;
  g[G_GATE] = 0.5f;
  g[G_SCATTER] = 0.4f;
  g[G_FILTER_ENV] = 0.15f;
  g[G_DELAY_TIME] = StepValue(7, kNumDelayNotes);  // 1.5 ticks
  g[G_DELAY_FEEDBACK] = 0.45f;
  g[G_DELAY_TONE] = 0.45f;
  g[G_DELAY_WOW] = 0.1f;
  g[G_DELAY_MIX] = 0.28f;
  g[G_CHORUS_RATE] = 0.35f;
  g[G_CHORUS_DEPTH] = 0.5f;
  g[G_CHORUS_TONE] = 0.5f;
  g[G_CHORUS_MODE] = StepValue(0, 4);
  g[G_CHORUS_MIX] = 0.15f;
  g[G_REVERB_PREDELAY] = 0.35f;
  g[G_REVERB_DECAY] = 0.7f;
  g[G_REVERB_TONE] = 0.45f;
  g[G_REVERB_MOD] = 0.5f;
  g[G_REVERB_MIX] = 0.42f;
  g[G_VOLUME] = 0.5f;
  g[G_WIDTH] = 0.5f;
  g[G_MASTER_FILTER] = 0.5f;
  g[G_TAPE] = 0.0f;
  g[G_GLOBAL_MIX] = 1.0f;
  // The delay on the electric piano and the vibraphone (and the audio
  // input); the strings and the choir stay out of it.
  g[G_DELAY_SEND_1] = 1.0f;
  g[G_DELAY_SEND_2] = 1.0f;
  g[G_DELAY_SEND_3] = 0.0f;
  g[G_DELAY_SEND_4] = 0.0f;
  g[G_DELAY_SEND_INPUT] = 1.0f;
  s->lane_index = 0;
  s->fx_page = 0;
  s->screen = SCREEN_LANES;
  s->load_held = false;
  s->octave_lock = false;
  s->hold = false;
  s->reverse = false;
  s->freeze = false;
}

static inline uint8_t ToByte(float v) {
  if (v < 0.0f) v = 0.0f;
  if (v > 1.0f) v = 1.0f;
  return static_cast<uint8_t>(v * 255.0f + 0.5f);
}

void PackRecord(const State& s, Record* r) {
  memset(r, 0, sizeof(*r));
  r->magic = kRecordMagic;
  r->version = kRecordVersion;
  r->lane_index = static_cast<uint8_t>(s.lane_index & 3);
  r->fx_page = static_cast<uint8_t>(s.fx_page & 3);
  r->screen = static_cast<uint8_t>(s.screen);
  r->flags = (s.octave_lock ? 1 : 0) | (s.hold ? 2 : 0) | (s.reverse ? 4 : 0);
  for (int l = 0; l < kNumLanes; ++l) {
    for (int p = 0; p < LANE_PARAM_LAST; ++p) {
      r->lane[l][p] = ToByte(s.lane[l][p]);
    }
  }
  for (int g = 0; g < G_LAST; ++g) {
    r->global[g] = ToByte(s.global[g]);
  }
}

bool UnpackRecord(const Record& r, State* s) {
  if (r.magic != kRecordMagic || (r.version != kRecordVersion &&
                                   r.version != 1) || r.screen > SCREEN_FX) {
    return false;
  }
  s->lane_index = r.lane_index & 3;
  s->fx_page = r.fx_page & 3;
  s->screen = r.screen;
  s->octave_lock = (r.flags & 1) != 0;
  s->hold = (r.flags & 2) != 0;
  s->reverse = (r.flags & 4) != 0;
  s->load_held = false;
  s->freeze = false;
  for (int l = 0; l < kNumLanes; ++l) {
    for (int p = 0; p < LANE_PARAM_LAST; ++p) {
      s->lane[l][p] = static_cast<float>(r.lane[l][p]) / 255.0f;
    }
  }
  for (int g = 0; g < G_LAST; ++g) {
    s->global[g] = static_cast<float>(r.global[g]) / 255.0f;
  }
  if (r.version == 1) {
    // Beta 1 saves had no delay sends: the factory ones.
    State defaults;
    DefaultState(&defaults);
    for (int g = G_DELAY_SEND_1; g <= G_DELAY_SEND_INPUT; ++g) {
      s->global[g] = defaults.global[g];
    }
  }
  return true;
}

}  // namespace rain
