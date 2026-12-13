// Rain (working name) — generative firmware for Mutable Instruments Clouds:
// panel-addressable parameters (MIT License).
//
// A random generator (Marbles-style: per-lane pulses, scale-quantized notes,
// a DEJA VU loop) plays four lanes of Overcast's engines, through Overcast's
// chorus, delay, plate reverb and master section (shared code, untouched).

#ifndef RAIN_RAIN_PARAMS_H_
#define RAIN_RAIN_PARAMS_H_

#include "stmlib/stmlib.h"

namespace rain {

const int kNumLanes = 4;
// Voices per lane. One, like a Marbles output into a monophonic voice: a new
// note takes over from the previous one (a 4 ms fade if it still sounds; the
// delay and reverb carry the tails). Four lanes of Overcast's engines, each
// with its own Juno filter, plus the effects use up to ~90% of the CPU (see
// rain/test/cpu_estimate.py): a second voice per lane does not fit.
const int kLaneVoices = 1;

// What a lane plays: one of Overcast's four held engines, or the DX7 engine
// with one of its eight banks (5 built in, 3 user banks from the setup area).
enum Sound {
  SOUND_STRINGS,
  SOUND_ORGAN,
  SOUND_CHOIR,
  SOUND_FM,
  SOUND_DX_BASS,        // DX7 bank 1: bass and synth (Plaits)
  SOUND_DX_KEYS_PERC,   // DX7 bank 2: keys, mallets, bells (Plaits)
  SOUND_DX_ORGAN_PADS,  // DX7 bank 3: organ, pads, strings, brass (Plaits)
  SOUND_DX_ORCHESTRA,   // DX7 bank 4: cellos, strings, horns (Overcast)
  SOUND_DX_EP,          // DX7 bank 5: electric pianos (Overcast)
  SOUND_DX_USER_1,
  SOUND_DX_USER_2,
  SOUND_DX_USER_3,
  SOUND_LAST
};

inline bool IsDxSound(int s) { return s >= SOUND_DX_BASS; }
inline int DxBankIndex(int s) { return s - SOUND_DX_BASS; }

// Per-lane parameters (orange screens, one set per lane).
enum LaneParam {
  LANE_DENSITY,     // POSITION: chance that a step plays (0 = lane off)
  LANE_RANGE,       // SIZE: how far notes wander from the lane's register
  LANE_CUTOFF,      // DENSITY: Juno filter
  LANE_TIMBRE,      // TEXTURE: engine timbre (DX7: voice 1..32)
  LANE_CHARACTER,   // BLEND: engine character (DX7: brightness)
  LANE_RATE,        // LOAD + POSITION: steps per clock tick (12 steps)
  LANE_REGISTER,    // LOAD + SIZE: octave, -2 .. +2 (5 steps)
  LANE_ATTACK,      // LOAD + DENSITY
  LANE_RELEASE,     // LOAD + TEXTURE
  LANE_SOUND,       // LOAD + BLEND: engine / DX7 bank (12 steps)
  LANE_PARAM_LAST
};

// Global parameters: the generator (red screen) and the four effect pages
// (green screens, as in Overcast).
enum GlobalParam {
  // Generator (red).
  G_SCALE,          // POSITION: 12 scales
  G_LOCK,           // SIZE: DEJA VU: random .. locked (noon) .. shuffled
  G_STEPS,          // DENSITY: thins the scale to its strongest notes
  G_LENGTH,         // TEXTURE: loop length (12 steps, 1..16)
  G_JITTER,         // BLEND: timing randomness
  // Generator, LOAD held.
  G_TEMPO,          // POSITION: internal tempo, or ratio of the external clock
  G_DYNAMICS,       // SIZE: random loudness per note
  G_GATE,           // DENSITY: note length (fraction of the lane's step)
  G_SCATTER,        // TEXTURE: random stereo position per note
  G_FILTER_ENV,     // BLEND: note envelope -> lane filter
  // Delay (green page 1).
  G_DELAY_TIME,     // note value of the clock (12 steps)
  G_DELAY_FEEDBACK,
  G_DELAY_TONE,
  G_DELAY_WOW,
  G_DELAY_MIX,
  // Chorus (green page 2).
  G_CHORUS_RATE,
  G_CHORUS_DEPTH,
  G_CHORUS_TONE,
  G_CHORUS_MODE,    // 4 steps
  G_CHORUS_MIX,
  // Reverb (green page 3).
  G_REVERB_PREDELAY,
  G_REVERB_DECAY,
  G_REVERB_TONE,
  G_REVERB_MOD,
  G_REVERB_MIX,
  // Master (green page 4).
  G_VOLUME,
  G_WIDTH,
  G_MASTER_FILTER,  // DJ filter: LP left, HP right, off at noon
  G_TAPE,
  G_GLOBAL_MIX,
  // Delay page, LOAD held: how much of each lane (and of the audio input)
  // goes into the delay. Chorus, reverb and master take every lane.
  G_DELAY_SEND_1,
  G_DELAY_SEND_2,
  G_DELAY_SEND_3,
  G_DELAY_SEND_4,
  G_DELAY_SEND_INPUT,
  G_LAST
};

enum Knob {
  KNOB_POSITION,
  KNOB_SIZE,
  KNOB_DENSITY,
  KNOB_TEXTURE,
  KNOB_BLEND,
  KNOB_LAST
};

enum Screen {
  SCREEN_LANES,       // orange: lanes 1-4 (LOAD tap = next lane)
  SCREEN_GENERATOR,   // red
  SCREEN_FX           // green: pages 1-4
};

// Knob layers.
enum Layer {
  LAYER_LANE,
  LAYER_LANE_SHIFT,
  LAYER_GENERATOR,
  LAYER_GENERATOR_SHIFT,
  LAYER_FX_1,
  LAYER_FX_2,
  LAYER_FX_3,
  LAYER_FX_4,
  LAYER_DELAY_SENDS,   // delay page + LOAD held
  LAYER_LAST
};

const int kNumFxPages = 4;
const int kNumKnobs = KNOB_LAST;
const int kNumScales = 12;
const int kNumRates = 12;
const int kNumRegisters = 5;
const int kNumLengths = 12;
const int kNumTempoRatios = 7;
const int kNumDelayNotes = 12;
const int kMaxLoop = 16;

// A parameter: lane parameters are 0..kLaneParams-1, globals follow.
const int kGlobalBase = 64;
inline bool IsLaneParam(int p) { return p < kGlobalBase; }

// The parameter each knob sets on each layer.
inline int LayerParam(int layer, int knob) {
  static const uint8_t kMap[LAYER_LAST][KNOB_LAST] = {
    { LANE_DENSITY, LANE_RANGE, LANE_CUTOFF, LANE_TIMBRE, LANE_CHARACTER },
    { LANE_RATE, LANE_REGISTER, LANE_ATTACK, LANE_RELEASE, LANE_SOUND },
    { kGlobalBase + G_SCALE, kGlobalBase + G_LOCK, kGlobalBase + G_STEPS,
      kGlobalBase + G_LENGTH, kGlobalBase + G_JITTER },
    { kGlobalBase + G_TEMPO, kGlobalBase + G_DYNAMICS, kGlobalBase + G_GATE,
      kGlobalBase + G_SCATTER, kGlobalBase + G_FILTER_ENV },
    { kGlobalBase + G_DELAY_TIME, kGlobalBase + G_DELAY_FEEDBACK,
      kGlobalBase + G_DELAY_TONE, kGlobalBase + G_DELAY_WOW,
      kGlobalBase + G_DELAY_MIX },
    { kGlobalBase + G_CHORUS_RATE, kGlobalBase + G_CHORUS_DEPTH,
      kGlobalBase + G_CHORUS_TONE, kGlobalBase + G_CHORUS_MODE,
      kGlobalBase + G_CHORUS_MIX },
    { kGlobalBase + G_REVERB_PREDELAY, kGlobalBase + G_REVERB_DECAY,
      kGlobalBase + G_REVERB_TONE, kGlobalBase + G_REVERB_MOD,
      kGlobalBase + G_REVERB_MIX },
    { kGlobalBase + G_VOLUME, kGlobalBase + G_WIDTH,
      kGlobalBase + G_MASTER_FILTER, kGlobalBase + G_TAPE,
      kGlobalBase + G_GLOBAL_MIX },
    { kGlobalBase + G_DELAY_SEND_1, kGlobalBase + G_DELAY_SEND_2,
      kGlobalBase + G_DELAY_SEND_3, kGlobalBase + G_DELAY_SEND_4,
      kGlobalBase + G_DELAY_SEND_INPUT },
  };
  return kMap[layer][knob];
}

// Discrete steps of a lane parameter (0 = continuous).
inline int LaneParamSteps(int p) {
  switch (p) {
    case LANE_RATE: return kNumRates;
    case LANE_REGISTER: return kNumRegisters;
    case LANE_SOUND: return SOUND_LAST;
    default: return 0;
  }
}

// Discrete steps of a global parameter (0 = continuous). The tempo knob is
// stepped only while an external clock plays (see Controls).
inline int GlobalParamSteps(int g) {
  switch (g) {
    case G_SCALE: return kNumScales;
    case G_LENGTH: return kNumLengths;
    case G_DELAY_TIME: return kNumDelayNotes;
    case G_CHORUS_MODE: return 4;
    default: return 0;
  }
}

}  // namespace rain

#endif  // RAIN_RAIN_PARAMS_H_
