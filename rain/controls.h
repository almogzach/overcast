// Rain — knobs, CV and gates -> generator and processor parameters
// (MIT License). Pure logic (no hardware access), fed with raw ADC values and
// gate levels once per 1 ms block, so it also runs on the host tests.
//
// Knob handling follows Overcast (poly4/controls.cc): smoothed ADC, relative
// takeover after any screen, lane or layer change (no jumps), stepped
// parameters with hysteresis, PITCH in semitones (or octaves) plus V/OCT.

#ifndef RAIN_CONTROLS_H_
#define RAIN_CONTROLS_H_

#include "stmlib/stmlib.h"

#include "clouds/drivers/adc.h"

#include "rain/dsp/rain_processor.h"
#include "rain/generator.h"
#include "rain/state.h"

namespace rain {

// Same layout as clouds::CalibrationData (flash sector 1, shared with the
// stock firmware, Parasites and Overcast).
struct CalibrationData {
  float pitch_offset;
  float pitch_scale;
  float offset[clouds::ADC_CHANNEL_LAST];
};
static_assert(sizeof(CalibrationData) == 48, "must match stock Clouds");

struct RawInputs {
  float adc[clouds::ADC_CHANNEL_LAST];  // 0..1, as Adc::float_value()
  bool freeze_gate;
  bool trigger_gate;
};

const float kDefaultCvGain = 0.1f;   // normalized ADC units per volt
const int kClockDelayBlocks = 2;     // lets V/OCT settle before a clock tick
const int kRootAtNoon = 24;          // C1, + 36 for the lanes: C4 at noon

class Controls {
 public:
  Controls() { }
  ~Controls() { }

  // root_at_noon: the setup block's PITCH-at-noon note (factory C1 = 24).
  void Init(CalibrationData* calibration, State* state,
            int root_at_noon = kRootAtNoon);

  // Hardware inputs -> state (knobs) and CV / gates. Then BuildParams().
  void Process(const RawInputs& in);
  // State -> parameters (also used alone by the host renderer).
  void BuildParams();
  // The delay time follows the generator's clock (call after the generator).
  void SetDelayTime(float tick_ms, float max_delay_samples);

  inline GeneratorParams* mutable_generator_params() { return &generator_; }
  inline const GeneratorParams& generator_params() const { return generator_; }
  inline const ProcessorParams& processor_params() const { return processor_; }
  inline void set_root(float root) { root_ = root; }
  inline void set_external_clock(bool e) { external_clock_ = e; }

  inline uint32_t now() const { return clock_; }
  inline bool knob_parked(int k) const { return !caught_[k]; }
  inline uint32_t knob_moved_at(int k) const { return moved_at_[k]; }
  inline int layer() const { return layer_; }
  inline float knob_travel() const { return knob_travel_; }
  // Stepped value shown by the LEDs (after a stepped knob moved).
  inline int last_stepped_param() const { return last_stepped_param_; }
  inline uint32_t last_stepped_at() const { return last_stepped_at_; }
  int StepIndex(int param) const;

  void CalibrateC1();
  bool CalibrateC3();

 private:
  void ProcessPitch(const RawInputs& in);
  void ProcessKnobs();
  void ProcessGates(const RawInputs& in);
  float CvVolts(int channel) const;
  int Stepped(int index_slot, float value, int steps);

  CalibrationData* calibration_;
  State* state_;
  GeneratorParams generator_;
  ProcessorParams processor_;
  uint32_t clock_;
  bool external_clock_;

  float smoothed_[clouds::ADC_CHANNEL_LAST];
  float last_raw_[clouds::ADC_CHANNEL_LAST];
  bool first_block_;

  int pitch_knob_index_;
  bool pitch_mode_octave_;
  float note_;
  int voct_semitone_;
  float root_;
  int root_at_noon_;

  int layer_key_;
  int layer_;
  float previous_knob_[kNumKnobs];
  bool caught_[kNumKnobs];
  uint32_t moved_at_[kNumKnobs];
  float knob_travel_;
  int last_stepped_param_;
  uint32_t last_stepped_at_;

  // Stepped indices (with hysteresis): 3 per lane, then the globals.
  enum {
    STEP_LANE = 0,                       // + 3 * lane: rate, register, sound
    STEP_SCALE = 3 * kNumLanes,
    STEP_LENGTH,
    STEP_DELAY,
    STEP_CHORUS_MODE,
    STEP_TEMPO_RATIO,
    STEP_LAST
  };
  int step_[STEP_LAST];

  float cv_lock_;
  float cv_density_;
  float cv_range_;

  bool previous_trigger_;
  bool clock_delay_[kClockDelayBlocks];
  bool previous_freeze_gate_;

  float cal_c1_voct_;
  float cal_offset_[clouds::ADC_CHANNEL_LAST];

  DISALLOW_COPY_AND_ASSIGN(Controls);
};

}  // namespace rain

#endif  // RAIN_CONTROLS_H_
