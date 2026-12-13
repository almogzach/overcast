// Rain — knobs, CV and gates (MIT License).

#include "rain/controls.h"

#include <algorithm>
#include <cmath>
#include <cstring>

namespace rain {

using poly4::RoundToInt;

static const float kPotSmoothing = 0.06f;   // per block (~16 ms)
static const float kCvSmoothing = 0.3f;
static const float kStepHysteresis = 0.15f;

static const int kKnobChannel[kNumKnobs] = {
  clouds::ADC_POSITION_POTENTIOMETER_CV,
  clouds::ADC_SIZE_POTENTIOMETER,
  clouds::ADC_DENSITY_POTENTIOMETER_CV,
  clouds::ADC_TEXTURE_POTENTIOMETER,
  clouds::ADC_BLEND_POTENTIOMETER,
};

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

void Controls::Init(CalibrationData* calibration, State* state,
                    int root_at_noon) {
  calibration_ = calibration;
  state_ = state;
  clock_ = 1;
  external_clock_ = false;
  std::fill(&smoothed_[0], &smoothed_[clouds::ADC_CHANNEL_LAST], 0.5f);
  std::fill(&last_raw_[0], &last_raw_[clouds::ADC_CHANNEL_LAST], 0.5f);
  first_block_ = true;
  pitch_knob_index_ = -1;
  pitch_mode_octave_ = state_->octave_lock;
  note_ = 0.0f;
  voct_semitone_ = 0;
  root_at_noon_ = root_at_noon;
  CONSTRAIN(root_at_noon_, 0, 60);
  root_ = static_cast<float>(root_at_noon_);
  layer_key_ = -1;
  layer_ = LAYER_LANE;
  for (int k = 0; k < kNumKnobs; ++k) {
    previous_knob_[k] = -1.0f;
    caught_[k] = false;
    moved_at_[k] = 0;
  }
  knob_travel_ = 0.0f;
  last_stepped_param_ = -1;
  last_stepped_at_ = 0;
  for (int i = 0; i < STEP_LAST; ++i) step_[i] = -1;
  cv_lock_ = cv_density_ = cv_range_ = 0.0f;
  previous_trigger_ = false;
  for (int i = 0; i < kClockDelayBlocks; ++i) clock_delay_[i] = false;
  previous_freeze_gate_ = false;
  cal_c1_voct_ = 0.0f;
  memset(&generator_, 0, sizeof(generator_));
  memset(&processor_, 0, sizeof(processor_));
  BuildParams();
}

float Controls::CvVolts(int channel) const {
  return (calibration_->offset[channel] - smoothed_[channel]) / kDefaultCvGain;
}

void Controls::Process(const RawInputs& in) {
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
    }
    smoothed_[i] = first_block_ ? v : smoothed_[i] + coefficient * (v - smoothed_[i]);
  }
  first_block_ = false;

  ProcessPitch(in);
  ProcessKnobs();
  ProcessGates(in);

  // CV: SIZE CV = LOCK (DEJA VU), TEXTURE CV = density of every lane,
  // BLEND CV = range of every lane. +-5 V sweeps the whole travel.
  cv_lock_ = CvVolts(clouds::ADC_SIZE_CV) * 0.1f;
  cv_density_ = CvVolts(clouds::ADC_TEXTURE_CV) * 0.1f;
  cv_range_ = CvVolts(clouds::ADC_BLEND_CV) * 0.1f;
  BuildParams();
}

void Controls::ProcessPitch(const RawInputs& in) {
  // Knob: semitones over +-2 octaves around C1 (or octaves only); V/OCT is
  // calibrated as on stock Clouds and snapped to semitones.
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
  float note = calibration_->pitch_offset +
      in.adc[clouds::ADC_V_OCT_CV] * calibration_->pitch_scale;
  if (fabsf(note - note_) > 0.5f) {
    note_ = note;
  } else {
    note_ += 0.2f * (note - note_);
  }
  if (fabsf(note_ - static_cast<float>(voct_semitone_)) > 0.65f) {
    voct_semitone_ = RoundToInt(note_);
  }
  root_ = static_cast<float>(root_at_noon_) + knob_semitones +
      static_cast<float>(voct_semitone_);
  CONSTRAIN(root_, 0.0f, 72.0f);
}

void Controls::ProcessKnobs() {
  int layer;
  switch (state_->screen) {
    case SCREEN_LANES:
      layer = state_->load_held ? LAYER_LANE_SHIFT : LAYER_LANE;
      break;
    case SCREEN_GENERATOR:
      layer = state_->load_held ? LAYER_GENERATOR_SHIFT : LAYER_GENERATOR;
      break;
    default:
      // The delay page has a LOAD layer: the delay sends.
      layer = (state_->load_held && (state_->fx_page & 3) == 0)
          ? LAYER_DELAY_SENDS : LAYER_FX_1 + (state_->fx_page & 3);
      break;
  }
  int key = layer * kNumLanes + (state_->lane_index & 3);
  if (key != layer_key_) {
    layer_key_ = key;
    layer_ = layer;
    for (int k = 0; k < kNumKnobs; ++k) {
      previous_knob_[k] = -1.0f;
      caught_[k] = false;
    }
  }
  for (int k = 0; k < kNumKnobs; ++k) {
    float knob = smoothed_[kKnobChannel[k]];
    CONSTRAIN(knob, 0.0f, 1.0f);
    if (previous_knob_[k] < 0.0f) {
      previous_knob_[k] = knob > 0.995f ? 1.0f : (knob < 0.005f ? 0.0f : knob);
      continue;
    }
    const float kDeadband = 0.004f;
    float before = previous_knob_[k];
    float tracked = before;
    if (knob > tracked + kDeadband) {
      tracked = knob - kDeadband;
    } else if (knob < tracked - kDeadband) {
      tracked = knob + kDeadband;
    }
    if (knob > 0.995f) {
      tracked = 1.0f;
    } else if (knob < 0.005f) {
      tracked = 0.0f;
    }
    if (tracked == before) continue;
    previous_knob_[k] = tracked;
    moved_at_[k] = clock_;
    knob_travel_ += fabsf(tracked - before);

    int param = LayerParam(layer_, k);
    float* value = ParamPtr(state_, param);
    if (!caught_[k]) {
      // Relative takeover: the value moves with the knob from where it is,
      // scaled so that both reach the end of travel together.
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
        v = tracked;
      }
      *value = v;
    } else {
      *value = tracked;
    }
    bool stepped = IsLaneParam(param)
        ? LaneParamSteps(param) != 0
        : (GlobalParamSteps(param - kGlobalBase) != 0 ||
           (param == kGlobalBase + G_TEMPO && external_clock_));
    if (stepped) {
      last_stepped_param_ = param;
      last_stepped_at_ = clock_;
    }
  }
}

void Controls::ProcessGates(const RawInputs& in) {
  bool rising = in.trigger_gate && !previous_trigger_;
  previous_trigger_ = in.trigger_gate;
  generator_.clock_edge = clock_delay_[0];
  for (int i = 0; i < kClockDelayBlocks - 1; ++i) {
    clock_delay_[i] = clock_delay_[i + 1];
  }
  clock_delay_[kClockDelayBlocks - 1] = rising;
  if (in.freeze_gate && !previous_freeze_gate_) state_->freeze = true;
  if (!in.freeze_gate && previous_freeze_gate_) state_->freeze = false;
  previous_freeze_gate_ = in.freeze_gate;
}

int Controls::Stepped(int slot, float value, int steps) {
  step_[slot] = Quantize(value, steps, step_[slot], kStepHysteresis);
  return step_[slot];
}

int Controls::StepIndex(int param) const {
  if (IsLaneParam(param)) {
    int l = state_->lane_index & 3;
    switch (param) {
      case LANE_RATE: return step_[STEP_LANE + 3 * l];
      case LANE_REGISTER: return step_[STEP_LANE + 3 * l + 1];
      case LANE_SOUND: return step_[STEP_LANE + 3 * l + 2];
      default: return -1;
    }
  }
  switch (param - kGlobalBase) {
    case G_SCALE: return step_[STEP_SCALE];
    case G_LENGTH: return step_[STEP_LENGTH];
    case G_DELAY_TIME: return step_[STEP_DELAY];
    case G_CHORUS_MODE: return step_[STEP_CHORUS_MODE];
    case G_TEMPO: return step_[STEP_TEMPO_RATIO];
    default: return -1;
  }
}

static inline float Clamp01(float x) {
  return x < 0.0f ? 0.0f : (x > 1.0f ? 1.0f : x);
}

void Controls::BuildParams() {
  const State& s = *state_;
  GeneratorParams& g = generator_;
  for (int l = 0; l < kNumLanes; ++l) {
    const float* v = s.lane[l];
    GeneratorLaneParams& gl = g.lane[l];
    // A lane turned fully down stays off whatever the CV says.
    gl.density = v[LANE_DENSITY] < kLaneOffBelow
        ? 0.0f : Clamp01(v[LANE_DENSITY] + cv_density_);
    gl.range = Clamp01(v[LANE_RANGE] + cv_range_);
    gl.rate = Stepped(STEP_LANE + 3 * l, v[LANE_RATE], kNumRates);
    gl.register_ = Stepped(STEP_LANE + 3 * l + 1, v[LANE_REGISTER], kNumRegisters);
    int sound = Stepped(STEP_LANE + 3 * l + 2, v[LANE_SOUND], SOUND_LAST);

    processor_.delay_send[l] = s.global[G_DELAY_SEND_1 + l];
    LaneSoundParams& lp = processor_.lane[l];
    lp.sound = sound;
    lp.timbre = v[LANE_TIMBRE];
    lp.character = v[LANE_CHARACTER];
    lp.cutoff = v[LANE_CUTOFF];
    lp.attack = v[LANE_ATTACK];
    lp.release = v[LANE_RELEASE];
    lp.filter_env = s.global[G_FILTER_ENV];
  }
  const float* gv = s.global;
  g.root = root_;
  g.scale = Stepped(STEP_SCALE, gv[G_SCALE], kNumScales);
  g.steps = gv[G_STEPS];
  g.lock = Clamp01(gv[G_LOCK] + cv_lock_);
  g.hold = s.hold;
  g.length = Stepped(STEP_LENGTH, gv[G_LENGTH], kNumLengths);
  g.jitter = gv[G_JITTER];
  g.tempo = gv[G_TEMPO];
  g.tempo_ratio = Stepped(STEP_TEMPO_RATIO, gv[G_TEMPO], kNumTempoRatios);
  g.dynamics = gv[G_DYNAMICS];
  g.gate = gv[G_GATE];
  g.scatter = gv[G_SCATTER];

  poly4::ChorusParams& c = processor_.chorus;
  c.rate = gv[G_CHORUS_RATE];
  c.depth = gv[G_CHORUS_DEPTH];
  c.tone = gv[G_CHORUS_TONE];
  c.mode = Stepped(STEP_CHORUS_MODE, gv[G_CHORUS_MODE], 4);
  c.mix = gv[G_CHORUS_MIX];

  poly4::DelayParams& d = processor_.delay;
  d.feedback = gv[G_DELAY_FEEDBACK];
  d.tone = gv[G_DELAY_TONE];
  d.wow = gv[G_DELAY_WOW];
  d.mix = gv[G_DELAY_MIX];
  d.reverse = s.reverse;
  d.freeze = s.freeze;
  Stepped(STEP_DELAY, gv[G_DELAY_TIME], kNumDelayNotes);

  poly4::ReverbParams& r = processor_.reverb;
  r.predelay = gv[G_REVERB_PREDELAY];
  r.decay = gv[G_REVERB_DECAY];
  r.tone = gv[G_REVERB_TONE];
  r.modulation = gv[G_REVERB_MOD];
  r.freeze = s.freeze;
  processor_.reverb_mix = gv[G_REVERB_MIX];

  processor_.master.volume = gv[G_VOLUME];
  processor_.master.width = gv[G_WIDTH];
  processor_.master.filter = gv[G_MASTER_FILTER];
  processor_.master.tape = gv[G_TAPE];
  processor_.global_mix = gv[G_GLOBAL_MIX];
  processor_.delay_send_input = gv[G_DELAY_SEND_INPUT];
  processor_.freeze = s.freeze;
}

void Controls::SetDelayTime(float tick_ms, float max_delay_samples) {
  // Note values of the clock tick: 1/4 .. 6 ticks.
  static const float kTicks[kNumDelayNotes] = {
    0.25f, 1.0f / 3.0f, 0.5f, 2.0f / 3.0f, 0.75f, 1.0f,
    4.0f / 3.0f, 1.5f, 2.0f, 3.0f, 4.0f, 6.0f };
  int index = step_[STEP_DELAY];
  CONSTRAIN(index, 0, kNumDelayNotes - 1);
  float samples = kTicks[index] * tick_ms * (poly4::kSampleRate * 0.001f);
  while (samples > max_delay_samples && samples > 64.0f) {
    samples *= 0.5f;  // too long: half the value
  }
  if (samples < 64.0f) samples = 64.0f;
  processor_.delay.time = samples;
}

void Controls::CalibrateC1() {
  cal_c1_voct_ = last_raw_[clouds::ADC_V_OCT_CV];
  for (int i = 0; i < clouds::ADC_CHANNEL_LAST; ++i) {
    cal_offset_[i] = last_raw_[i];
  }
}

bool Controls::CalibrateC3() {
  float c3 = last_raw_[clouds::ADC_V_OCT_CV];
  float delta = c3 - cal_c1_voct_;
  if (!(delta > -0.5f && delta < -0.0f)) {
    return false;
  }
  calibration_->pitch_scale = 24.0f / delta;
  calibration_->pitch_offset = 12.0f - calibration_->pitch_scale * cal_c1_voct_;
  for (int i = 0; i < clouds::ADC_CHANNEL_LAST; ++i) {
    if (i == clouds::ADC_V_OCT_CV) continue;
    calibration_->offset[i] = cal_offset_[i];
  }
  return true;
}

}  // namespace rain
