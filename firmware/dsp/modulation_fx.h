// Poly-4 — string-machine ensemble chorus and rotary speaker (MIT License).

#ifndef POLY4_DSP_MODULATION_FX_H_
#define POLY4_DSP_MODULATION_FX_H_

#include "stmlib/stmlib.h"

#include <algorithm>

#include "poly4/dsp/dsp_util.h"

namespace poly4 {

const size_t kEnsembleBufferSize = 512;   // floats (2 KB, CCM)
const size_t kRotaryBufferSize = 128;     // floats
const float kEnsembleBaseDelay = 220.0f;  // samples (6.9 ms)
const float kEnsembleSlowDepth = 80.0f;   // samples (2.5 ms) at 0.55 Hz
const float kEnsembleFastDepth = 6.0f;    // samples (0.19 ms) at 5.9 Hz

// Interpolated read from a power-of-two circular float buffer.
inline float ReadFractional(
    const float* buffer, size_t mask, size_t write_ptr, float delay) {
  float position = static_cast<float>(write_ptr) - delay;
  int32_t i = static_cast<int32_t>(position);
  if (position < static_cast<float>(i)) --i;  // floor for negative values
  float f = position - static_cast<float>(i);
  float a = buffer[static_cast<size_t>(i) & mask];
  float b = buffer[static_cast<size_t>(i + 1) & mask];
  return a + (b - a) * f;
}

// Three-tap BBD-style ensemble (Solina flavour): one mono input, three taps
// with slow + fast modulation 120 degrees apart, spread to stereo.
class Ensemble {
 public:
  Ensemble() { }
  ~Ensemble() { }

  void Init(float* buffer) {
    buffer_ = buffer;
    std::fill(&buffer_[0], &buffer_[kEnsembleBufferSize], 0.0f);
    write_ptr_ = 0;
    slow_phase_ = 0.0f;
    fast_phase_ = 0.0f;
    for (int i = 0; i < 3; ++i) {
      delay_[i] = kEnsembleBaseDelay;
    }
  }

  // Adds the wet ensemble signal (scaled by depth) to out.
  void Process(const float* in, StereoFrame* out, float depth, size_t size) {
    const float kSlowRate = 0.55f / kSampleRate * static_cast<float>(size);
    const float kFastRate = 5.9f / kSampleRate * static_cast<float>(size);
    slow_phase_ += kSlowRate;
    if (slow_phase_ >= 1.0f) slow_phase_ -= 1.0f;
    fast_phase_ += kFastRate;
    if (fast_phase_ >= 1.0f) fast_phase_ -= 1.0f;

    float target[3];
    float step[3];
    for (int i = 0; i < 3; ++i) {
      float offset = static_cast<float>(i) * (1.0f / 3.0f);
      target[i] = kEnsembleBaseDelay +
          kEnsembleSlowDepth * SineF(slow_phase_ + offset) +
          kEnsembleFastDepth * SineF(fast_phase_ + offset);
      step[i] = (target[i] - delay_[i]) / static_cast<float>(size);
    }
    const size_t mask = kEnsembleBufferSize - 1;
    float gain = depth * 0.7f;
    for (size_t n = 0; n < size; ++n) {
      buffer_[write_ptr_] = in[n];
      float t[3];
      for (int i = 0; i < 3; ++i) {
        delay_[i] += step[i];
        t[i] = ReadFractional(buffer_, mask, write_ptr_, delay_[i]);
      }
      out[n].l += gain * (t[0] + 0.5f * t[1]);
      out[n].r += gain * (t[2] + 0.5f * t[1]);
      write_ptr_ = (write_ptr_ + 1) & mask;
    }
  }

 private:
  float* buffer_;
  size_t write_ptr_;
  float slow_phase_;
  float fast_phase_;
  float delay_[3];

  DISALLOW_COPY_AND_ASSIGN(Ensemble);
};

// Two-rotor speaker cabinet. Low band (drum) gets amplitude modulation, high
// band (horn) gets doppler + amplitude modulation, opposite on L/R. Speeds
// ramp with separate inertia for horn and drum.
class Rotary {
 public:
  Rotary() { }
  ~Rotary() { }

  void Init(float* buffer) {
    buffer_ = buffer;
    std::fill(&buffer_[0], &buffer_[kRotaryBufferSize], 0.0f);
    write_ptr_ = 0;
    lp_ = 0.0f;
    horn_phase_ = drum_phase_ = 0.0f;
    horn_speed_ = 0.8f;
    drum_speed_ = 0.67f;
    amount_ = 0.0f;
    previous_horn_lfo_ = previous_drum_lfo_ = 0.0f;
  }

  // mode: < 0.33 off, < 0.66 slow (chorale), otherwise fast (tremolo).
  // in: mono, out: written (dry when off, rotary when on, crossfaded).
  void Process(
      const float* in, const StereoFrame* dry, StereoFrame* out,
      float mode, size_t size) {
    float target_amount = mode < 0.33f ? 0.0f : 1.0f;
    float horn_target = mode < 0.66f ? 0.8f : 6.8f;
    float drum_target = mode < 0.66f ? 0.67f : 5.9f;
    float block_time = static_cast<float>(size) / kSampleRate;
    horn_speed_ += (horn_target - horn_speed_) * (block_time / 0.6f);
    drum_speed_ += (drum_target - drum_speed_) * (block_time / 3.0f);

    horn_phase_ += horn_speed_ * block_time;
    if (horn_phase_ >= 1.0f) horn_phase_ -= 1.0f;
    drum_phase_ += drum_speed_ * block_time;
    if (drum_phase_ >= 1.0f) drum_phase_ -= 1.0f;

    float horn_lfo = SineF(horn_phase_);
    float horn_lfo_cos = SineF(horn_phase_ + 0.25f);
    float drum_lfo = SineF(drum_phase_);
    float horn_step = (horn_lfo - previous_horn_lfo_) / static_cast<float>(size);
    float drum_step = (drum_lfo - previous_drum_lfo_) / static_cast<float>(size);
    float h = previous_horn_lfo_;
    float d = previous_drum_lfo_;
    previous_horn_lfo_ = horn_lfo;
    previous_drum_lfo_ = drum_lfo;

    const size_t mask = kRotaryBufferSize - 1;
    const float kCrossover = 0.145f;  // ~800 Hz one-pole
    float amount_step = (target_amount - amount_) * (1.0f / 32.0f) /
        static_cast<float>(size);
    for (size_t n = 0; n < size; ++n) {
      h += horn_step;
      d += drum_step;
      amount_ += amount_step;
      float x = in[n];
      lp_ += kCrossover * (x - lp_);
      float high = x - lp_;
      buffer_[write_ptr_] = high;
      float horn_l = ReadFractional(buffer_, mask, write_ptr_, 24.0f + 14.0f * h);
      float horn_r = ReadFractional(buffer_, mask, write_ptr_, 24.0f - 14.0f * h);
      write_ptr_ = (write_ptr_ + 1) & mask;
      float am = 0.35f * horn_lfo_cos;
      float wet_l = lp_ * (1.0f + 0.18f * d) + horn_l * (1.0f + am);
      float wet_r = lp_ * (1.0f - 0.18f * d) + horn_r * (1.0f - am);
      out[n].l = dry[n].l + amount_ * (wet_l - dry[n].l);
      out[n].r = dry[n].r + amount_ * (wet_r - dry[n].r);
    }
    CONSTRAIN(amount_, 0.0f, 1.0f);
  }

 private:
  float* buffer_;
  size_t write_ptr_;
  float lp_;
  float horn_phase_;
  float drum_phase_;
  float horn_speed_;
  float drum_speed_;
  float amount_;
  float previous_horn_lfo_;
  float previous_drum_lfo_;

  DISALLOW_COPY_AND_ASSIGN(Rotary);
};

}  // namespace poly4

#endif  // POLY4_DSP_MODULATION_FX_H_
