// Poly-4 — knobs, CV and gates -> processor parameters (MIT License).

#include "poly4/controls.h"

#include <algorithm>
#include <cmath>
#include <cstring>

namespace poly4 {

using namespace stmlib;

static const float kPotSmoothing = 0.06f;   // per block (~16 ms)
static const float kCvSmoothing = 0.3f;
static const float kStepHysteresis = 0.15f;
static const float kEdgeThreshold = 0.12f;  // ~1.2 V jump within 2 ms
static const uint32_t kMaxClockInterval = 2500;  // ms
static const uint32_t kStuckHigh = 1500;          // ms

// ADC channel of each layered knob (POSITION is read through the clock
// detector, see ProcessPosition()).
static const int kKnobChannel[kNumLayeredKnobs] = {
  -1,
  clouds::ADC_SIZE_POTENTIOMETER,
  clouds::ADC_DENSITY_POTENTIOMETER_CV,
  clouds::ADC_TEXTURE_POTENTIOMETER,
  clouds::ADC_BLEND_POTENTIOMETER,
};

static const int kCvChannel[3] = {
  clouds::ADC_SIZE_CV,
  clouds::ADC_TEXTURE_CV,
  clouds::ADC_BLEND_CV,
};

// POSITION without a clock: two exponential halves, so that the dial is
// spread evenly in musical terms. 7 o'clock 20 ms, 9 o'clock 55 ms, noon
// 250 ms (slapback and doubling below, rhythmic echoes above), 3 o'clock
// 600 ms, 5 o'clock 1.2 s.
static inline float DelayKnobSeconds(float x) {
  if (x < 0.5f) return ExpMap(2.0f * x, 0.02f, 0.25f);
  return ExpMap(2.0f * x - 1.0f, 0.25f, 1.2f);
}

// Quantizes x (0..1) into n bins with hysteresis around the previous index.
static int Quantize(float x, int n, int previous, float hysteresis) {
  float scaled = x * static_cast<float>(n) - 0.5f;
  if (previous < 0 ||
      fabsf(scaled - static_cast<float>(previous)) > 0.5f + hysteresis) {
    int i = RoundToInt(scaled);
    CONSTRAIN(i, 0, n - 1);
    return i;
  }
  return previous;
}

void Controls::Init(const Config* config, CalibrationData* calibration,
                    ChordCvCalibration* chord_cv, PanelState* state) {
  config_ = config;
  calibration_ = calibration;
  chord_cv_ = chord_cv;
  state_ = state;
  clock_ = 1;
  std::fill(&smoothed_[0], &smoothed_[clouds::ADC_CHANNEL_LAST], 0.5f);
  std::fill(&last_raw_[0], &last_raw_[clouds::ADC_CHANNEL_LAST], 0.5f);
  first_block_ = true;

  pitch_knob_index_ = -1;
  pitch_mode_octave_ = state_->octave_lock;
  note_ = 0.0f;
  voct_semitone_ = 0;
  root_ = static_cast<float>(config_->root_at_noon);

  std::fill(&position_history_[0], &position_history_[3], 0.5f);
  position_high_ = false;
  high_since_ = 0;
  position_knob_ = 0.5f;
  last_edge_ = 0;
  clock_period_ = 500.0f;
  clock_edges_ = 0;
  clock_present_ = false;
  note_value_index_ = -1;

  layer_key_ = -1;
  layer_ = LAYER_SYNTH;
  for (int k = 0; k < kNumLayeredKnobs; ++k) {
    previous_knob_[k] = -1.0f;
    caught_[k] = false;
    moved_at_[k] = 0;
  }
  caught_at_ = 0;
  knob_travel_ = 0.0f;
  for (int p = 0; p < PARAM_LAST; ++p) {
    cv_mod_[p] = 0.0f;
    int steps = ParamSteps(p);
    step_index_[p] = steps ? Quantize(Value(*state_, p), steps, -1, 0.0f) : 0;
  }
  chord_index_ = step_index_[PARAM_CHORD];
  chord_cv_steps_ = 0;
  previous_slot_ = state_->slot & 3;

  previous_trigger_ = false;
  last_gate_at_ = 0;
  gate_seen_ = false;
  trigger_note_ = 0;
  note_key_valid_ = false;
  note_triggered_ = false;
  previous_freeze_gate_ = false;
  for (int i = 0; i < kTrigDelayBlocks; ++i) {
    trigger_delay_[i] = false;
    gate_delay_[i] = false;
  }
  trigger_out_ = false;
  gate_out_ = false;

  cal_c1_voct_ = 0.0f;
  cal_c1_size_ = 0.0f;
  memset(&params_, 0, sizeof(params_));
  BuildParams();
}

float Controls::CvVolts(int channel) const {
  float zero = calibration_->offset[channel];
  float gain = kDefaultCvGain;
  if (channel == clouds::ADC_SIZE_CV && chord_cv_->calibrated) {
    zero = chord_cv_->zero_volt_adc;
    gain = chord_cv_->gain;
  }
  return (zero - smoothed_[channel]) / gain;
}

float Controls::EffectiveValue(int param) const {
  float v = Value(*state_, param) + cv_mod_[param];
  CONSTRAIN(v, 0.0f, 1.0f);
  return v;
}

void Controls::Process(const RawInputs& in, float max_delay_samples) {
  ++clock_;
  for (int i = 0; i < clouds::ADC_CHANNEL_LAST; ++i) {
    float v = in.adc[i];
    last_raw_[i] = v;
    if (i == clouds::ADC_POSITION_POTENTIOMETER_CV ||
        i == clouds::ADC_DENSITY_POTENTIOMETER_CV) {
      v = 1.0f - v;
    }
    float coefficient = kPotSmoothing;
    if (i == clouds::ADC_SIZE_CV || i == clouds::ADC_TEXTURE_CV ||
        i == clouds::ADC_BLEND_CV) {
      coefficient = kCvSmoothing;
    } else if (i == clouds::ADC_V_OCT_CV) {
      coefficient = 1.0f;  // handled with its own smoothing below
    }
    if (first_block_) {
      smoothed_[i] = v;
    } else {
      smoothed_[i] += coefficient * (v - smoothed_[i]);
    }
  }
  if (first_block_) {
    for (int i = 0; i < 3; ++i) {
      position_history_[i] = 1.0f - in.adc[clouds::ADC_POSITION_POTENTIOMETER_CV];
    }
    position_knob_ = position_history_[0];
  }
  first_block_ = false;

  ProcessPitch(in);
  ProcessPosition(1.0f - in.adc[clouds::ADC_POSITION_POTENTIOMETER_CV]);
  ProcessLayeredKnobs();
  ProcessDelayTime(max_delay_samples);
  ProcessGates(in);
  BuildParams();
}

void Controls::ProcessPitch(const RawInputs& in) {
  // Knob: semitones over +-2 octaves (49 bins, the setup's root at noon,
  // factory C1), or octaves only. The root never goes under C0.
  if (state_->octave_lock != pitch_mode_octave_) {
    pitch_mode_octave_ = state_->octave_lock;
    pitch_knob_index_ = -1;
  }
  float knob = smoothed_[clouds::ADC_PITCH_POTENTIOMETER];
  int steps = pitch_mode_octave_ ? 5 : 49;
  pitch_knob_index_ = Quantize(knob, steps, pitch_knob_index_, 0.2f);
  float knob_semitones = pitch_mode_octave_
      ? 12.0f * static_cast<float>(pitch_knob_index_ - 2)
      : static_cast<float>(pitch_knob_index_ - 24);

  // V/OCT: stock Clouds calibration and smoothing, then semitone snapping.
  float note = calibration_->pitch_offset +
      in.adc[clouds::ADC_V_OCT_CV] * calibration_->pitch_scale;
  if (fabsf(note - note_) > 0.5f) {
    note_ = note;
  } else {
    note_ += 0.2f * (note - note_);
  }
  float voct = note_;
  if (config_->voct_quantize) {
    if (fabsf(note_ - static_cast<float>(voct_semitone_)) > 0.65f) {
      voct_semitone_ = RoundToInt(note_);
    }
    voct = static_cast<float>(voct_semitone_);
  }

  root_ = static_cast<float>(config_->root_at_noon) + knob_semitones + voct;
  CONSTRAIN(root_, 12.0f, 96.0f);
}

void Controls::ProcessPosition(float v) {
  float d = v - position_history_[1];
  if (!position_high_ && d > kEdgeThreshold) {
    position_high_ = true;
    high_since_ = clock_;
    uint32_t interval = clock_ - last_edge_;
    if (last_edge_ != 0 && interval >= 8 && interval <= kMaxClockInterval) {
      float p = static_cast<float>(interval);
      if (clock_edges_ > 0 && fabsf(p - clock_period_) < 0.3f * clock_period_) {
        clock_period_ += 0.25f * (p - clock_period_);
      } else {
        clock_period_ = p;
      }
      ++clock_edges_;
      if (clock_edges_ >= 2 && !clock_present_) {
        clock_present_ = true;
        note_value_index_ = -1;
      }
    } else {
      clock_edges_ = 0;
    }
    last_edge_ = clock_;
  } else if (position_high_ && d < -kEdgeThreshold) {
    position_high_ = false;
  }
  if (position_high_ && clock_ - high_since_ > kStuckHigh) {
    position_high_ = false;  // a DC step, not a clock pulse
  }
  if (clock_edges_ > 0 || clock_present_) {
    float limit = clock_period_ * 2.2f + 30.0f;
    if (limit > static_cast<float>(kMaxClockInterval)) {
      limit = static_cast<float>(kMaxClockInterval);
    }
    if (static_cast<float>(clock_ - last_edge_) > limit) {
      clock_present_ = false;
      clock_edges_ = 0;
    }
  }
  // The knob is read between clock pulses only.
  if (!position_high_ && fabsf(d) < 0.05f) {
    position_knob_ += kPotSmoothing * (v - position_knob_);
  }
  position_history_[2] = position_history_[1];
  position_history_[1] = position_history_[0];
  position_history_[0] = v;
}

// Delay time from the stored DELAY_TIME value (set by POSITION on green
// page 1): free time, or a note value when a clock is present.
void Controls::ProcessDelayTime(float max_delay_samples) {
  float knob = Value(*state_, PARAM_DELAY_TIME);
  CONSTRAIN(knob, 0.0f, 1.0f);
  float samples;
  if (clock_present_) {
    note_value_index_ = Quantize(knob, kNumNoteValues, note_value_index_,
                                 kStepHysteresis);
    float beats = static_cast<float>(
        config_->note_value_milli[note_value_index_]) * 0.001f;
    float quarter_ms = clock_period_ * static_cast<float>(config_->clock_ppqn);
    samples = beats * quarter_ms * (kSampleRate * 0.001f);
    while (samples > max_delay_samples && samples > 32.0f) {
      samples *= 0.5f;  // too long: an octave down
    }
  } else {
    note_value_index_ = -1;
    samples = DelayKnobSeconds(knob) * kSampleRate;
  }
  if (samples > max_delay_samples) samples = max_delay_samples;
  params_.delay.time = samples;
}

void Controls::ProcessLayeredKnobs() {
  int layer = CurrentLayer(*state_);
  int slot = state_->slot & 3;
  // Any screen, layer or slot change parks the knobs: the stored values
  // they control just changed.
  int key = layer * kNumSlots + slot;
  if (key != layer_key_) {
    layer_key_ = key;
    layer_ = layer;
    for (int k = 0; k < kNumLayeredKnobs; ++k) {
      previous_knob_[k] = -1.0f;
      caught_[k] = false;
    }
  }
  for (int k = 0; k < kNumLayeredKnobs; ++k) {
    float knob = k == KNOB_POSITION ? position_knob_ : smoothed_[kKnobChannel[k]];
    CONSTRAIN(knob, 0.0f, 1.0f);
    if (previous_knob_[k] < 0.0f) {
      // New layer (or boot): the stored value stays until the knob reaches
      // it.
      previous_knob_[k] = knob > 0.995f ? 1.0f : (knob < 0.005f ? 0.0f : knob);
      continue;
    }
    // Deadband tracker: ADC noise never registers as movement.
    const float kDeadband = 0.004f;
    float before = previous_knob_[k];
    float tracked = before;
    if (knob > tracked + kDeadband) {
      tracked = knob - kDeadband;
    } else if (knob < tracked - kDeadband) {
      tracked = knob + kDeadband;
    }
    if (tracked == before) continue;
    // The ends of the travel snap to exactly 0 and 1.
    if (knob > 0.995f) {
      tracked = 1.0f;
    } else if (knob < 0.005f) {
      tracked = 0.0f;
    }
    if (tracked == before) continue;
    previous_knob_[k] = tracked;
    moved_at_[k] = clock_;
    knob_travel_ += fabsf(tracked - before);

    int param = config_->layer_map[layer_][k];
    if (param >= PARAM_LAST) continue;  // unassigned knob
    float* value = ValuePtr(state_, param);

    if (!caught_[k]) {
      // Relative takeover (value scaling): after a screen, slot or layer
      // change the stored value moves with the knob from where it is, never
      // jumping, scaled so that value and knob reach the end of travel
      // together. Once they meet, the knob controls the value directly.
      float v = *value;
      float delta = tracked - before;
      if (delta > 0.0f) {
        float room = 1.0f - before;
        v = room > 0.001f ? v + delta * (1.0f - v) / room : 1.0f;
      } else {
        v = before > 0.001f ? v + delta * v / before : 0.0f;
      }
      CONSTRAIN(v, 0.0f, 1.0f);
      if (fabsf(v - tracked) < 0.002f) {
        caught_[k] = true;
        caught_at_ = clock_;
        v = tracked;
      }
      *value = v;
      continue;
    }
    *value = tracked;
  }
}

void Controls::ProcessGates(const RawInputs& in) {
  bool rising = in.trigger_gate && !previous_trigger_;
  previous_trigger_ = in.trigger_gate;
  if (rising) {
    last_gate_at_ = clock_;
    gate_seen_ = true;
  }
  trigger_out_ = trigger_delay_[0];
  gate_out_ = gate_delay_[0];
  for (int i = 0; i < kTrigDelayBlocks - 1; ++i) {
    trigger_delay_[i] = trigger_delay_[i + 1];
    gate_delay_[i] = gate_delay_[i + 1];
  }
  trigger_delay_[kTrigDelayBlocks - 1] = rising;
  gate_delay_[kTrigDelayBlocks - 1] = in.trigger_gate;

  if (in.freeze_gate && !previous_freeze_gate_) state_->freeze = true;
  if (!in.freeze_gate && previous_freeze_gate_) state_->freeze = false;
  previous_freeze_gate_ = in.freeze_gate;
}

void Controls::BuildParams() {
  // CV destinations.
  std::fill(&cv_mod_[0], &cv_mod_[PARAM_LAST], 0.0f);
  int chord_cv_steps = 0;
  for (int j = 0; j < 3; ++j) {
    int param = config_->cv_map[j];
    if (param >= PARAM_LAST) continue;
    float volts = CvVolts(kCvChannel[j]);
    if (param == PARAM_CHORD) {
      float x = config_->chord_cv_mode == 0 ? volts * 12.0f : volts * 12.0f / 5.0f;
      if (fabsf(x - static_cast<float>(chord_cv_steps_)) > 0.7f) {
        chord_cv_steps_ = RoundToInt(x);
      }
      chord_cv_steps = chord_cv_steps_;
    } else {
      cv_mod_[param] += volts * 0.2f;  // +-5 V sweeps the full range
    }
  }

  // Stepped parameters (with hysteresis). A slot change swaps the per-slot
  // values: those are resynchronized without hysteresis.
  int current_slot = state_->slot & 3;
  bool slot_changed = current_slot != previous_slot_;
  previous_slot_ = current_slot;
  for (int p = 0; p < PARAM_LAST; ++p) {
    int steps = ParamSteps(p);
    if (!steps) continue;
    float effective = EffectiveValue(p);
    if (slot_changed && p < kNumSlotParams) {
      step_index_[p] = Quantize(effective, steps, -1, 0.0f);
    } else {
      step_index_[p] = Quantize(effective, steps, step_index_[p],
                                kStepHysteresis);
    }
  }
  chord_index_ = ((step_index_[PARAM_CHORD] + chord_cv_steps) % kNumChords +
                  kNumChords) % kNumChords;

  SynthParams& s = params_.synth;
  int engine = config_->slot_engine[current_slot];
  CONSTRAIN(engine, 0, ENGINE_LAST - 1);
  s.engine = engine;
  s.root = root_;
  s.table = step_index_[PARAM_TABLE];
  s.chord = chord_index_;
  s.voicing = step_index_[PARAM_VOICING];
  s.timbre = EffectiveValue(PARAM_TIMBRE);
  s.character = EffectiveValue(PARAM_CHARACTER);
  s.cutoff = EffectiveValue(PARAM_CUTOFF);
  s.spread = EffectiveValue(PARAM_SPREAD);
  s.drift = EffectiveValue(PARAM_DRIFT);
  s.attack = EffectiveValue(PARAM_ATTACK);
  s.release = EffectiveValue(PARAM_RELEASE);
  s.env_filter = EffectiveValue(PARAM_ENV_FILTER);
  // Note-change triggers: on a triggered slot, a new chord, root, table or
  // voicing fires the envelope by itself (turning POSITION plays stabs; a
  // sequencer's V/OCT alone plays them), unless TRIG has had gates in the
  // last 2 s: then the gates decide. Slot changes never fire it.
  bool drone = state_->slot_drone[current_slot];
  if (fabsf(root_ - static_cast<float>(trigger_note_)) > 0.6f) {
    trigger_note_ = RoundToInt(root_);
  }
  int key[4] = { trigger_note_, chord_index_, s.table, s.voicing };
  bool key_changed = !note_key_valid_ ||
      key[0] != last_note_key_[0] || key[1] != last_note_key_[1] ||
      key[2] != last_note_key_[2] || key[3] != last_note_key_[3];
  bool gates_in_use = gate_seen_ && clock_ - last_gate_at_ < kGateMemory;
  note_triggered_ = !drone && note_key_valid_ && key_changed && !slot_changed &&
      !gates_in_use;
  std::copy(&key[0], &key[4], &last_note_key_[0]);
  note_key_valid_ = true;

  s.gate = drone ? false : gate_out_;
  s.trigger = !drone && (trigger_out_ || note_triggered_);
  s.drone = drone;
  s.glide = EffectiveValue(PARAM_GLIDE);
  s.bank = DxBank(config_->slot_bank[current_slot]);
  s.strum = static_cast<float>(config_->slot_strum[current_slot]) * (1.0f / 255.0f);
  s.wave = config_->slot_wave[current_slot];
  s.slot_changed = slot_changed;

  ChorusParams& c = params_.chorus;
  c.rate = EffectiveValue(PARAM_CHORUS_RATE);
  c.depth = EffectiveValue(PARAM_CHORUS_DEPTH);
  c.tone = EffectiveValue(PARAM_CHORUS_TONE);
  c.mode = step_index_[PARAM_CHORUS_MODE];
  c.mix = EffectiveValue(PARAM_CHORUS_MIX);

  DelayParams& d = params_.delay;
  d.feedback = EffectiveValue(PARAM_DELAY_FEEDBACK);
  d.tone = EffectiveValue(PARAM_DELAY_TONE);
  d.wow = EffectiveValue(PARAM_DELAY_WOW);
  d.mix = EffectiveValue(PARAM_DELAY_MIX);
  d.reverse = state_->reverse;
  d.freeze = state_->freeze;

  ReverbParams& r = params_.reverb;
  r.predelay = EffectiveValue(PARAM_REVERB_PREDELAY);
  r.decay = EffectiveValue(PARAM_REVERB_DECAY);
  r.tone = EffectiveValue(PARAM_REVERB_TONE);
  r.modulation = EffectiveValue(PARAM_REVERB_MOD);
  r.freeze = state_->freeze;
  params_.reverb_mix = EffectiveValue(PARAM_REVERB_MIX);

  params_.master.volume = EffectiveValue(PARAM_VOLUME);
  params_.master.width = EffectiveValue(PARAM_WIDTH);
  params_.master.filter = EffectiveValue(PARAM_MASTER_FILTER);
  params_.master.tape = EffectiveValue(PARAM_TAPE);
  params_.global_mix = EffectiveValue(PARAM_GLOBAL_MIX);
  params_.freeze = state_->freeze;
}

void Controls::CalibrateC1() {
  cal_c1_voct_ = last_raw_[clouds::ADC_V_OCT_CV];
  cal_c1_size_ = last_raw_[clouds::ADC_SIZE_CV];
  for (int i = 0; i < clouds::ADC_CHANNEL_LAST; ++i) {
    cal_offset_[i] = last_raw_[i];
  }
}

bool Controls::CalibrateC3() {
  float c3 = last_raw_[clouds::ADC_V_OCT_CV];
  float c1 = cal_c1_voct_;
  float delta = c3 - c1;
  if (!(delta > -0.5f && delta < -0.0f)) {
    return false;  // nothing changes
  }
  calibration_->pitch_scale = 24.0f / delta;
  calibration_->pitch_offset = 12.0f - calibration_->pitch_scale * c1;
  for (int i = 0; i < clouds::ADC_CHANNEL_LAST; ++i) {
    if (i == clouds::ADC_V_OCT_CV || i == clouds::ADC_SIZE_CV) continue;
    calibration_->offset[i] = cal_offset_[i];
  }
  // Chord CV: calibrated too when the same pitch CV was multed into SIZE CV.
  float s1 = cal_c1_size_;
  float s3 = last_raw_[clouds::ADC_SIZE_CV];
  if (s1 - s3 > 0.05f) {
    chord_cv_->gain = 0.5f * (s1 - s3);
    chord_cv_->zero_volt_adc = s1 + chord_cv_->gain;
    chord_cv_->calibrated = true;
    calibration_->offset[clouds::ADC_SIZE_CV] = chord_cv_->zero_volt_adc;
  } else {
    calibration_->offset[clouds::ADC_SIZE_CV] = 0.5f * (s1 + s3);
    chord_cv_->calibrated = false;
  }
  return true;
}

}  // namespace poly4
