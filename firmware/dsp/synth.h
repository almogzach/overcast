// Poly-4 — 4-voice chord synthesizer (MIT License).

#ifndef POLY4_DSP_SYNTH_H_
#define POLY4_DSP_SYNTH_H_

#include "stmlib/stmlib.h"

#include "poly4/config.h"
#include "poly4/dsp/dsp_util.h"
#include "poly4/dsp/engines.h"
#include "poly4/dsp/dx_engine.h"
#include "poly4/dsp/envelope.h"
#include "poly4/dsp/juno_filter.h"

namespace poly4 {

struct SynthParams {
  float root;            // MIDI note number of the chord root
  int table;             // 0..3
  int chord;             // 0..11
  int voicing;           // 0..7
  int engine;            // EngineId
  float timbre;          // 0..1
  float character;       // 0..1
  float spread;          // 0..1
  float drift;           // 0..1
  float attack;          // 0..1 (5 ms .. 10 s)
  float release;         // 0..1 (50 ms .. 10 s)
  float cutoff;          // 0..1 (250 Hz .. 14.4 kHz)
  float env_filter;      // 0..1 (0 .. 2 octaves)
  bool gate;             // TRIG level (triggered mode)
  bool trigger;          // TRIG rising edge (or note-change trigger) this block
  bool drone;
  float glide;           // 0 = off, else 5 ms .. 2 s portamento
  // v1.0, struck engines (DX7).
  const uint8_t* bank;   // DX7: the slot's 32-voice bank (NULL = built-in 1)
  float strum;           // 0..1: 0 .. kStrumMaxMs between strings, low to high
  int wave;              // Strings waveform (StringsWave)
  bool slot_changed;     // the slot changed this block (v1.0)
};

// Voicing transforms (applied to the 4 ascending chord tones).
enum Voicing {
  VOICING_CLOSE,
  VOICING_INVERSION_1,
  VOICING_INVERSION_2,
  VOICING_INVERSION_3,
  VOICING_DROP_2,
  VOICING_OPEN,
  VOICING_WIDE,
  VOICING_BASS
};

// Per-voice note-change swell (no glide): a voice whose note changes fades
// out, switches pitch while silent, then swells back in over the attack time.
enum VoiceStage {
  VOICE_STEADY,
  VOICE_FADE_OUT,
  VOICE_SWELL
};

const float kVoiceFadeOutTime = 0.025f;  // seconds
const float kVoiceMinFadeOutTime = 0.003f;
const float kGlideOffBelow = 0.01f;   // GLIDE knob: fully left = off
const float kGlideMin = 0.005f;       // seconds to 95%
const float kGlideMax = 2.0f;
const float kCutoffMin = 250.0f;          // Hz
const float kCutoffMax = 14400.0f;
const float kVoiceFollowRange = 0.3f;    // semitones followed directly (CV)
const float kSilentLevel = 0.02f;        // envelope level counted as silent
// Struck engines: a short trigger still holds the DX7 key down this long
// (patch envelopes need a gate; a 5 ms pulse would release them at once).
const int32_t kStruckMinGateBlocks = 150;  // 150 ms at 1 kHz block rate
const float kStrumMaxMs = 80.0f;
// Switching to a triggered slot never plays it: what was sounding releases
// this fast, and the slot waits for a trigger or a chord change.
const float kSlotChangeRelease = 0.03f;

class Synth {
 public:
  Synth() { }
  ~Synth() { }

  void Init(float* ensemble_buffer, float* rotary_buffer);

  // Renders one block (size <= kBlockSize) into out (overwritten).
  void Render(const SynthParams& p, const Config& config,
              StereoFrame* out, size_t size);

  // Chord tones (MIDI) for the given parameters, before voice leading.
  static void ComputeChord(const SynthParams& p, const Config& config,
                           float* notes);

  inline float envelope() const { return envelope_.value(); }
  inline const float* voice_pitch() const { return pitch_; }
  inline const float* voice_target() const { return target_; }
  inline const float* voice_gain() const { return voice_gain_; }
  inline int engine() const { return engine_; }
  inline const DxEngine& dx() const { return dx_; }
  inline DxEngine* mutable_dx() { return &dx_; }
  // Test hook: strikes sent to the struck engine in the last block.
  inline const bool* last_strike() const { return last_strike_; }

  // Test hooks.
  void set_deterministic(bool d) { deterministic_ = d; }
  void set_solo_voice(int v) { solo_voice_ = v; }
  void set_trim_enabled(bool e) {
    trim_enabled_ = e;
    dx_.set_voice_trim_enabled(e);
  }
  void SnapPitches() {
    for (int v = 0; v < kNumVoices; ++v) {
      pitch_[v] = target_[v];
      voice_gain_[v] = 1.0f;
      voice_stage_[v] = VOICE_STEADY;
    }
  }

 private:
  void UpdatePitches(const SynthParams& p, const Config& config,
                     float attack_seconds, size_t size);
  void RenderEngine(int engine, const VoiceRender& r, StereoFrame* out,
                    float* mono, size_t size);

  StringsEngine strings_;
  OrganEngine organ_;
  ChoirEngine choir_;
  FmEngine fm_;
  DxEngine dx_;
  Envelope envelope_;
  JunoFilter filter_;

  int engine_;
  float engine_fade_;
  float trim_;
  bool trim_enabled_;
  bool initialized_chord_;
  float target_[kNumVoices];  // assigned chord tones (after voice leading)
  float pitch_[kNumVoices];   // sounding pitch
  float voice_gain_[kNumVoices];
  VoiceStage voice_stage_[kNumVoices];
  float drift_value_[kNumVoices];
  float drift_target_[kNumVoices];
  int32_t drift_counter_[kNumVoices];
  bool deterministic_;
  int solo_voice_;

  // Struck engines.
  bool struck_;                          // engine_ plays strikes
  int last_engine_;                      // engine rendered in the last block
  bool previous_drone_;
  bool strike_pending_[kNumVoices];      // note changed: strike next block
  int32_t strum_countdown_[kNumVoices];  // blocks until the strike, -1 = none
  int32_t gate_hold_;                    // blocks left of the minimum gate
  float held_note_[kNumVoices];          // note sent to the struck engine
  bool slot_change_release_;             // fast release until a trigger
  float post_gain_;                      // DX7 gain after the filter

  float mono_[kBlockSize];
  bool last_strike_[kNumVoices];

  DISALLOW_COPY_AND_ASSIGN(Synth);
};

}  // namespace poly4

#endif  // POLY4_DSP_SYNTH_H_
