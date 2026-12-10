// Poly-4 — master section (MIT License).
//
// stereo width (mid/side) -> volume (0.5 = unity, up to +6 dB) -> tape
// (saturation, head loss and a little hiss; bypassed at 0) -> DJ filter
// (low-pass below noon, high-pass above, off around noon) -> transparent
// look-ahead peak limiter (-1 dBFS, 1 ms look-ahead, 150 ms release). The
// limiter only acts on peaks: below the threshold the signal is untouched,
// so even full volume never clips.

#ifndef POLY4_DSP_MASTER_H_
#define POLY4_DSP_MASTER_H_

#include "stmlib/stmlib.h"
#include "stmlib/dsp/filter.h"

#include "stmlib/utils/random.h"

#include "poly4/dsp/dsp_util.h"

namespace poly4 {

struct MasterParams {
  float volume;   // 0..1 (0.5 = unity, 1 = +6 dB)
  float width;    // 0..1 (0.5 = unity)
  float filter;   // 0..1 (< 0.47 low-pass, > 0.53 high-pass)
  float tape;     // 0..1 (0 = clean, bypassed)
};

const float kLimiterThreshold = 0.891f;  // -1 dBFS

class Master {
 public:
  Master() { }
  ~Master() { }

  void Init() {
    for (int c = 0; c < 2; ++c) {
      filter_[c].Init();
    }
    filter_log_hz_ = 14.0f;
    filter_cutoff_ = 0.45f;
    lp_amount_ = hp_amount_ = 0.0f;
    tape_amount_ = 0.0f;
    tape_lp_[0] = tape_lp_[1] = 0.0f;
    volume_ = 1.0f;
    gain_ = 1.0f;
    previous_target_ = 1.0f;
    gain_reduction_ = 0.0f;
    for (size_t n = 0; n < kBlockSize; ++n) {
      delayed_[n].l = delayed_[n].r = 0.0f;
    }
  }

  // Processes a block in place (output delayed by one block).
  void Process(const MasterParams& p, StereoFrame* io, size_t size) {
    float inverse_size = 1.0f / static_cast<float>(size);

    // --- Width.
    float side_gain = 2.0f * p.width;

    // --- Volume: linear gain 0 .. 2 (noon = unity), ramped.
    float volume_target = 2.0f * p.volume;
    CONSTRAIN(volume_target, 0.0f, 2.0f);
    float volume = volume_;
    float volume_step = (volume_target - volume_) * inverse_size;
    volume_ = volume_target;

    // --- Tape: pre-gain 0 .. +12 dB into a soft clipper, normalized so that
    // a -6 dBFS peak keeps its level, head loss 16 kHz -> 6 kHz and hiss up
    // to -66 dBFS; faded in over the first 10% of the knob.
    float tape = p.tape;
    CONSTRAIN(tape, 0.0f, 1.0f);
    float pre_gain = FastExp2(2.0f * tape);
    float makeup = 0.5f / SoftClip(0.5f * pre_gain);
    float tape_target = tape * 10.0f;
    CONSTRAIN(tape_target, 0.0f, 1.0f);
    float tape_amount = tape_amount_;
    float tape_step = (tape_target - tape_amount_) * inverse_size;
    tape_amount_ = tape_target;
    float head_loss = OnePoleCoefficient(
        kSampleRate / (6.2831853f * ExpMap(tape, 16000.0f, 6000.0f)));
    float hiss = 0.0005f * tape;

    // --- DJ filter (2-pole SVF, Q 0.75), cutoff smoothed in octaves.
    float f = p.filter;
    float lp_target = 0.0f, hp_target = 0.0f;
    float target_log_hz;
    if (f < 0.5f) {
      float x = f / 0.47f;
      CONSTRAIN(x, 0.0f, 1.0f);
      target_log_hz = 5.9f + (13.8f - 5.9f) * x;   // 60 Hz .. 14.3 kHz
      lp_target = (0.47f - f) / 0.05f;
    } else {
      float x = (f - 0.53f) / 0.47f;
      CONSTRAIN(x, 0.0f, 1.0f);
      target_log_hz = 3.9f + (12.3f - 3.9f) * x;   // 15 Hz .. 5 kHz
      hp_target = (f - 0.53f) / 0.05f;
    }
    CONSTRAIN(lp_target, 0.0f, 1.0f);
    CONSTRAIN(hp_target, 0.0f, 1.0f);
    filter_log_hz_ += 0.1f * (target_log_hz - filter_log_hz_);
    float cutoff = FastExp2(filter_log_hz_) / kSampleRate;
    CONSTRAIN(cutoff, 0.0002f, 0.45f);
    filter_cutoff_ = cutoff;
    float lp_amount = lp_amount_;
    float lp_step = (lp_target - lp_amount_) * inverse_size;
    float hp_amount = hp_amount_;
    float hp_step = (hp_target - hp_amount_) * inverse_size;
    lp_amount_ = lp_target;
    hp_amount_ = hp_target;

    // The filter only runs while it is (or is becoming) audible. It starts
    // from rest, faded in from 0%, so engaging it never clicks.
    bool filter_active = lp_amount > 0.0f || hp_amount > 0.0f ||
        lp_target > 0.0f || hp_target > 0.0f;
    if (!filter_active) {
      filter_[0].Init();
      filter_[1].Init();
    } else {
      filter_[0].set_f_q<stmlib::FREQUENCY_ACCURATE>(filter_cutoff_, 0.75f);
      filter_[1].set(filter_[0]);
    }
    float peak = 0.0f;
    for (size_t n = 0; n < size; ++n) {
      tape_amount += tape_step;
      volume += volume_step;
      lp_amount += lp_step;
      hp_amount += hp_step;
      float mid = 0.5f * (io[n].l + io[n].r);
      float side = 0.5f * (io[n].l - io[n].r) * side_gain;
      float l = (mid + side) * volume;
      float r = (mid - side) * volume;
      if (tape_amount > 0.0f) {
        tape_lp_[0] += head_loss * (SoftClip(l * pre_gain) * makeup - tape_lp_[0]);
        tape_lp_[1] += head_loss * (SoftClip(r * pre_gain) * makeup - tape_lp_[1]);
        float t_l = tape_lp_[0] +
            hiss * static_cast<float>(stmlib::Random::GetSample()) * (1.0f / 32768.0f);
        float t_r = tape_lp_[1] +
            hiss * static_cast<float>(stmlib::Random::GetSample()) * (1.0f / 32768.0f);
        l += (t_l - l) * tape_amount;
        r += (t_r - r) * tape_amount;
      } else {
        tape_lp_[0] = l;
        tape_lp_[1] = r;
      }
      if (filter_active) {
        float lp_l, hp_l, lp_r, hp_r;
        filter_[0].Process<stmlib::FILTER_MODE_LOW_PASS,
                           stmlib::FILTER_MODE_HIGH_PASS>(l, &lp_l, &hp_l);
        filter_[1].Process<stmlib::FILTER_MODE_LOW_PASS,
                           stmlib::FILTER_MODE_HIGH_PASS>(r, &lp_r, &hp_r);
        l += (lp_l - l) * lp_amount + (hp_l - l) * hp_amount;
        r += (lp_r - r) * lp_amount + (hp_r - r) * hp_amount;
      }
      io[n].l = l;
      io[n].r = r;
      float a = fabsf(l) > fabsf(r) ? fabsf(l) : fabsf(r);
      if (a > peak) peak = a;
    }

    // --- Look-ahead limiter. The block just computed is held back; the
    // previous block is output with a gain ramp that already respects the
    // peaks of both blocks.
    float target = peak > kLimiterThreshold ? kLimiterThreshold / peak : 1.0f;
    float release = gain_ + (1.0f - gain_) * 0.0066f;  // ~150 ms
    float gain_end = release;
    if (previous_target_ < gain_end) gain_end = previous_target_;
    if (target < gain_end) gain_end = target;
    float gain = gain_;
    float gain_step = (gain_end - gain_) * inverse_size;
    gain_ = gain_end;
    previous_target_ = target;
    gain_reduction_ = 1.0f - gain_end;
    for (size_t n = 0; n < size; ++n) {
      gain += gain_step;
      StereoFrame current = io[n];
      float l = delayed_[n].l * gain;
      float r = delayed_[n].r * gain;
      CONSTRAIN(l, -1.0f, 1.0f);
      CONSTRAIN(r, -1.0f, 1.0f);
      io[n].l = l;
      io[n].r = r;
      delayed_[n] = current;
    }
  }

  inline float gain_reduction() const { return gain_reduction_; }

 private:
  stmlib::Svf filter_[2];
  float filter_log_hz_;
  float filter_cutoff_;
  float lp_amount_;
  float hp_amount_;
  float tape_amount_;
  float tape_lp_[2];
  float volume_;
  float gain_;
  float previous_target_;
  float gain_reduction_;
  StereoFrame delayed_[kBlockSize];

  DISALLOW_COPY_AND_ASSIGN(Master);
};

}  // namespace poly4

#endif  // POLY4_DSP_MASTER_H_
