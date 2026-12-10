// Poly-4 — knobs, CV and gates -> processor parameters (MIT License).
//
// Pure logic (no hardware access): fed with raw ADC values and gate levels
// once per audio block (1 kHz), so it runs identically on the host tests.

#ifndef POLY4_CONTROLS_H_
#define POLY4_CONTROLS_H_

#include "stmlib/stmlib.h"

#include "clouds/drivers/adc.h"

#include "poly4/config.h"
#include "poly4/dsp/processor.h"
#include "poly4/params.h"

namespace poly4 {

// Identical layout to clouds::CalibrationData (stock + Parasites), stored in
// flash sector 1 and never rewritten except by calibration.
struct CalibrationData {
  float pitch_offset;
  float pitch_scale;
  float offset[clouds::ADC_CHANNEL_LAST];
};
static_assert(sizeof(CalibrationData) == 48, "must match stock Clouds");

const float kDefaultCvGain = 0.1f;   // normalized ADC units per volt (estimate)
const int kTrigDelayBlocks = 3;       // lets V/OCT settle before a trigger
const uint32_t kGateMemory = 2000;    // ms: TRIG counts as patched this long

struct RawInputs {
  float adc[clouds::ADC_CHANNEL_LAST];  // 0..1, as Adc::float_value()
  bool freeze_gate;
  bool trigger_gate;
};

// Everything the player can change from the panel; persisted on save.
// Engine parameters (the first kNumSlotParams ids) live in the four engine
// slots (orange LEDs); everything else is global.
struct PanelState {
  float value[PARAM_LAST];                       // global parameters
  float slot_value[kNumSlots][kNumSlotParams];   // per-slot parameters
  int slot;           // orange LED 1-4: engine slot
  int fx_page;        // green LED 1-4: effect page
  bool fx_mode;       // false: orange (engine) screens, true: green (FX)
  bool load_held;     // transient (UI): envelope layer on orange screens
  bool octave_lock;
  bool slot_drone[kNumSlots];  // v0.9: drone (true) or triggered, per slot
  bool reverse;       // FREEZE button: reverse delay
  bool freeze;        // FREEZE jack: hold delay + reverb (not saved)
};

inline bool SlotDrone(const PanelState& s) { return s.slot_drone[s.slot & 3]; }

inline float* ValuePtr(PanelState* s, int param) {
  return param < kNumSlotParams ? &s->slot_value[s->slot & 3][param]
                                : &s->value[param];
}
inline float Value(const PanelState& s, int param) {
  return param < kNumSlotParams ? s.slot_value[s.slot & 3][param]
                                : s.value[param];
}

// Knob layer for the current panel state.
inline int CurrentLayer(const PanelState& s) {
  if (!s.fx_mode) {
    return s.load_held ? LAYER_SYNTH_SHIFT : LAYER_SYNTH;
  }
  return LAYER_FX_1 + (s.fx_page & 3);
}

struct ChordCvCalibration {
  bool calibrated;
  float zero_volt_adc;   // ADC reading at 0 V
  float gain;            // ADC units per volt (positive)
};

class Controls {
 public:
  Controls() { }
  ~Controls() { }

  void Init(const Config* config, CalibrationData* calibration,
            ChordCvCalibration* chord_cv, PanelState* state);

  // Call once per block, before Processor::Process().
  void Process(const RawInputs& in, float max_delay_samples);

  inline const ProcessorParams& params() const { return params_; }
  inline uint32_t now() const { return clock_; }

  // Takeover status of the five layered knobs. After a screen, slot or
  // layer change a knob moves the stored value relatively (scaled so both
  // reach the end of travel together); once they meet it is "caught" and
  // controls the value directly.
  inline bool knob_parked(int k) const { return !caught_[k]; }
  inline uint32_t knob_moved_at(int k) const { return moved_at_[k]; }
  inline uint32_t caught_at() const { return caught_at_; }
  inline int layer() const { return layer_; }
  // Total knob travel so far (the UI cancels a button action when a knob was
  // turned while the button was held).
  inline float knob_travel() const { return knob_travel_; }

  // Clock on the POSITION jack.
  inline bool clocked() const { return clock_present_; }
  inline float clock_period_ms() const { return clock_period_; }
  inline float delay_time_samples() const { return params_.delay.time; }
  inline int note_value_index() const { return note_value_index_; }

  // Calibration (power-on + LOAD). Returns false on implausible readings.
  void CalibrateC1();
  bool CalibrateC3();

  // Exposed for tests.
  inline float root() const { return params_.synth.root; }
  // A chord or note change fired the envelope this block (triggered slots,
  // no TRIG gates lately).
  inline bool note_triggered() const { return note_triggered_; }
  inline float position_knob() const { return position_knob_; }

 private:
  void ProcessPitch(const RawInputs& in);
  void ProcessPosition(float value);
  void ProcessDelayTime(float max_delay_samples);
  void ProcessLayeredKnobs();
  void ProcessGates(const RawInputs& in);
  void BuildParams();
  float CvVolts(int channel) const;
  float EffectiveValue(int param) const;

  const Config* config_;
  CalibrationData* calibration_;
  ChordCvCalibration* chord_cv_;
  PanelState* state_;
  ProcessorParams params_;
  uint32_t clock_;

  float smoothed_[clouds::ADC_CHANNEL_LAST];
  float last_raw_[clouds::ADC_CHANNEL_LAST];
  bool first_block_;

  // Pitch.
  int pitch_knob_index_;
  bool pitch_mode_octave_;
  float note_;
  int voct_semitone_;
  float root_;

  // POSITION: clock detector + knob (read between clock pulses).
  float position_history_[3];
  bool position_high_;
  uint32_t high_since_;
  float position_knob_;
  uint32_t last_edge_;
  float clock_period_;
  int clock_edges_;
  bool clock_present_;
  int note_value_index_;

  // Layered knobs (POSITION, SIZE, DENSITY, TEXTURE, BLEND).
  int layer_key_;
  float previous_knob_[kNumLayeredKnobs];  // deadband-tracked knob position
  bool caught_[kNumLayeredKnobs];
  uint32_t moved_at_[kNumLayeredKnobs];
  uint32_t caught_at_;
  int layer_;
  float knob_travel_;
  int step_index_[PARAM_LAST];

  // CV destinations.
  float cv_mod_[PARAM_LAST];
  int chord_cv_steps_;
  int chord_index_;
  int previous_slot_;

  // Gates.
  bool previous_trigger_;
  bool trigger_delay_[kTrigDelayBlocks];
  bool gate_delay_[kTrigDelayBlocks];
  bool previous_freeze_gate_;
  bool trigger_out_;
  bool gate_out_;
  // Note-change triggers (v0.9).
  uint32_t last_gate_at_;
  bool gate_seen_;
  int trigger_note_;
  int last_note_key_[4];  // root semitone, chord, table, voicing
  bool note_key_valid_;
  bool note_triggered_;

  // Calibration scratch.
  float cal_c1_voct_;
  float cal_c1_size_;
  float cal_offset_[clouds::ADC_CHANNEL_LAST];

  DISALLOW_COPY_AND_ASSIGN(Controls);
};

}  // namespace poly4

#endif  // POLY4_CONTROLS_H_
