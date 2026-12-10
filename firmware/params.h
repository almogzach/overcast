// Poly-4 — panel-addressable parameters (MIT License, based on Mutable
// Instruments Clouds by Emilie Gillet).

#ifndef POLY4_PARAMS_H_
#define POLY4_PARAMS_H_

#include "stmlib/stmlib.h"

namespace poly4 {

// Every parameter is stored as a normalized 0..1 value. Stepped parameters
// are quantized with hysteresis by the controls layer. The first
// kNumSlotParams parameters are stored per engine slot (orange LEDs): a slot
// is a complete sound (engine, chord, voicing, filter, envelope).
enum ParamId {
  // Per slot.
  PARAM_TIMBRE,           // engine main sweep
  PARAM_CHARACTER,        // engine second dimension
  PARAM_CUTOFF,           // Juno filter
  PARAM_CHORD,            // 12 steps
  PARAM_VOICING,          // 8 steps (spread)
  PARAM_TABLE,            // 4 steps (chord table)
  PARAM_ATTACK,
  PARAM_RELEASE,
  PARAM_ENV_FILTER,       // envelope -> filter amount
  PARAM_DRIFT,            // analog detune
  // Global synth.
  PARAM_SPREAD,           // stereo spread of the 4 voices
  // Delay (green page 1).
  PARAM_DELAY_TIME,       // free time or clocked note value
  PARAM_DELAY_FEEDBACK,
  PARAM_DELAY_TONE,       // bass <-> treble on the repeats, 0.5 flat
  PARAM_DELAY_WOW,        // wow and flutter
  PARAM_DELAY_MIX,
  // Chorus (green page 2).
  PARAM_CHORUS_RATE,
  PARAM_CHORUS_DEPTH,
  PARAM_CHORUS_TONE,      // dark <-> bright wet signal, 0.5 flat
  PARAM_CHORUS_MODE,      // 4 steps
  PARAM_CHORUS_MIX,
  // Reverb (green page 3).
  PARAM_REVERB_PREDELAY,
  PARAM_REVERB_DECAY,
  PARAM_REVERB_TONE,      // dark (high cut) <-> thin (low cut), 0.5 open
  PARAM_REVERB_MOD,
  PARAM_REVERB_MIX,
  // Master (green page 4).
  PARAM_VOLUME,           // 0.5 = unity, 1 = +6 dB (limited)
  PARAM_WIDTH,            // 0.5 = unity
  PARAM_MASTER_FILTER,    // < 0.5 low-pass, > 0.5 high-pass, centre off
  PARAM_TAPE,             // 0 = clean (bypassed)
  PARAM_GLOBAL_MIX,       // dry synth <-> whole effects chain
  // v0.9: global glide (0 = off; 5 ms .. 2 s portamento on note changes).
  PARAM_GLIDE,
  PARAM_LAST
};

const int kNumSlotParams = PARAM_DRIFT + 1;
const int kMaxParams = 32;          // Room reserved in the config block.
const uint8_t kParamNone = 0xff;    // Unassigned knob.
static_assert(PARAM_LAST <= kMaxParams, "the config block holds kMaxParams defaults");

// The five layered knobs.
enum Knob {
  KNOB_POSITION,
  KNOB_SIZE,
  KNOB_DENSITY,
  KNOB_TEXTURE,
  KNOB_BLEND,
  KNOB_LAST
};

// Knob layers.
enum Layer {
  LAYER_SYNTH,            // orange
  LAYER_SYNTH_SHIFT,      // orange + LOAD held
  LAYER_FX_1,             // green pages 1..4
  LAYER_FX_2,
  LAYER_FX_3,
  LAYER_FX_4,
  LAYER_LAST
};

enum ChorusMode {
  CHORUS_MODE_I,          // one slow voice, wide (Juno I)
  CHORUS_MODE_II,         // one faster, deeper voice (Juno II)
  CHORUS_MODE_I_II,       // fast shallow vibrato chorus (Juno I+II)
  CHORUS_MODE_ENSEMBLE,   // three voices 120 degrees apart (string machine)
  CHORUS_MODE_LAST
};

enum EngineId {
  ENGINE_STRINGS,
  ENGINE_ORGAN,
  ENGINE_CHOIR,
  ENGINE_FM,
  ENGINE_DX,              // v1.0: DX7 patches (struck: own note-ons)
  ENGINE_PLUCK,           // v1.0: plucked strings and mallets (struck)
  ENGINE_LAST
};

// Engines that play their own note-ons (strikes) instead of a held tone.
inline bool IsStruckEngine(int engine) {
  return engine == ENGINE_DX || engine == ENGINE_PLUCK;
}

// Strings waveform (v1.0, setup page): the saw ensemble of v0.9, Juno-style
// pulse with PWM, or both.
enum StringsWave {
  STRINGS_WAVE_SAW,
  STRINGS_WAVE_PULSE,
  STRINGS_WAVE_SAW_PULSE,
  STRINGS_WAVE_LAST
};

const int kNumChords = 12;
const int kNumVoicings = 8;
const int kNumTables = 4;
const int kNumVoices = 4;
const int kNumSlots = 4;
const int kNumFxPages = 4;
const int kNumLayeredKnobs = KNOB_LAST;
const int kNumNoteValues = 12;

// Number of discrete steps for a parameter (0 = continuous).
inline int ParamSteps(int id) {
  switch (id) {
    case PARAM_CHORD: return kNumChords;
    case PARAM_VOICING: return kNumVoicings;
    case PARAM_TABLE: return kNumTables;
    case PARAM_CHORUS_MODE: return CHORUS_MODE_LAST;
    default: return 0;
  }
}

}  // namespace poly4

#endif  // POLY4_PARAMS_H_
