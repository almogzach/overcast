// Poly-4 — stereo chorus (MIT License).
//
// BBD-style modulated delay on each channel, in four modes:
//   I         one slow voice, left and right modulated in opposite phase
//             (Juno-60 chorus I: wide and gentle)
//   II        the same, faster and deeper (Juno-60 chorus II)
//   I+II      fast, shallow vibrato-chorus (Juno-60 I+II)
//   ENSEMBLE  three voices 120 degrees apart with slow + fast modulation
//             (string-machine ensemble, the richest)
// RATE scales the modulation speed of the mode, DEPTH its width, TONE tilts
// the wet signal (left darker like a BBD, right thinner), MIX is an
// equal-power dry/wet. At MIX 0 the chorus is bypassed (only the delay lines
// keep running, so turning it up never clicks).

#ifndef POLY4_DSP_CHORUS_H_
#define POLY4_DSP_CHORUS_H_

#include "stmlib/stmlib.h"

#include "poly4/dsp/dsp_util.h"
#include "poly4/dsp/modulation_fx.h"
#include "poly4/params.h"

namespace poly4 {

const size_t kChorusBufferSize = 512;  // floats per channel (16 ms)

struct ChorusParams {
  float rate;    // 0..1
  float depth;   // 0..1
  float tone;    // 0..1 (0.5 flat)
  int mode;      // ChorusMode
  float mix;     // 0..1
};

class Chorus {
 public:
  Chorus() { }
  ~Chorus() { }

  // buffer: 2 x kChorusBufferSize floats.
  void Init(float* buffer) {
    buffer_[0] = buffer;
    buffer_[1] = buffer + kChorusBufferSize;
    for (size_t i = 0; i < 2 * kChorusBufferSize; ++i) buffer[i] = 0.0f;
    write_ = 0;
    slow_phase_ = fast_phase_ = 0.0f;
    for (int i = 0; i < 6; ++i) delay_[i] = 200.0f;
    lp_[0] = lp_[1] = hp_[0] = hp_[1] = 0.0f;
    mix_ = 0.0f;
  }

  void Process(const ChorusParams& p, StereoFrame* io, size_t size) {
    const size_t mask = kChorusBufferSize - 1;
    float inverse_size = 1.0f / static_cast<float>(size);
    float mix = p.mix;
    CONSTRAIN(mix, 0.0f, 1.0f);
    bool active = mix > 0.0f || mix_ > 0.0f;
    if (!active) {
      // Bypassed: keep the lines filled.
      for (size_t n = 0; n < size; ++n) {
        buffer_[0][write_] = io[n].l;
        buffer_[1][write_] = io[n].r;
        write_ = (write_ + 1) & mask;
      }
      return;
    }

    // Mode: rates (Hz), depths (samples) and centre delay (samples).
    float rate = p.rate;
    float depth = p.depth;
    float slow_hz, fast_hz, slow_depth, fast_depth, centre;
    int voices = 1;
    switch (p.mode) {
      case CHORUS_MODE_II:
        slow_hz = ExpMap(rate, 0.15f, 4.0f) * 1.66f;
        slow_depth = 20.0f + 120.0f * depth;
        fast_hz = 0.0f; fast_depth = 0.0f;
        centre = 220.0f;
        break;
      case CHORUS_MODE_I_II:
        slow_hz = ExpMap(rate, 2.0f, 10.0f);
        slow_depth = 2.0f + 14.0f * depth;
        fast_hz = 0.0f; fast_depth = 0.0f;
        centre = 120.0f;
        break;
      case CHORUS_MODE_ENSEMBLE:
        slow_hz = ExpMap(rate, 0.15f, 2.0f);
        slow_depth = 20.0f + 80.0f * depth;
        fast_hz = 5.9f;
        fast_depth = 2.0f + 5.0f * depth;
        centre = 220.0f;
        voices = 3;
        break;
      default:  // CHORUS_MODE_I
        slow_hz = ExpMap(rate, 0.1f, 3.0f);
        slow_depth = 15.0f + 90.0f * depth;
        fast_hz = 0.0f; fast_depth = 0.0f;
        centre = 200.0f;
        break;
    }
    slow_phase_ += slow_hz * static_cast<float>(size) / kSampleRate;
    if (slow_phase_ >= 1.0f) slow_phase_ -= 1.0f;
    fast_phase_ += fast_hz * static_cast<float>(size) / kSampleRate;
    if (fast_phase_ >= 1.0f) fast_phase_ -= 1.0f;

    // Target delays at the end of the block: taps 0..2 left, 3..5 right.
    float target[6];
    if (voices == 1) {
      float lfo = Triangle(slow_phase_);
      target[0] = centre + slow_depth * lfo;
      target[3] = centre - slow_depth * lfo;   // opposite phase on the right
    } else {
      for (int v = 0; v < 3; ++v) {
        float offset = static_cast<float>(v) * (1.0f / 3.0f);
        float d = centre + slow_depth * SineF(slow_phase_ + offset) +
            fast_depth * SineF(fast_phase_ + offset);
        target[v] = d;
        target[3 + v] = centre + slow_depth * SineF(slow_phase_ + offset + 0.5f) +
            fast_depth * SineF(fast_phase_ + offset + 0.5f);
      }
    }
    float step[6] = { 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f };
    for (int i = 0; i < 6; ++i) {
      if (voices == 1 && (i % 3) != 0) continue;
      CONSTRAIN(target[i], 4.0f, static_cast<float>(kChorusBufferSize - 4));
      step[i] = (target[i] - delay_[i]) * inverse_size;
    }

    // Tone on the wet signal.
    float lp_hz = 16000.0f, hp_hz = 20.0f;
    if (p.tone < 0.48f) {
      lp_hz = ExpMap(p.tone / 0.48f, 2000.0f, 16000.0f);
    } else if (p.tone > 0.52f) {
      hp_hz = ExpMap((p.tone - 0.52f) / 0.48f, 20.0f, 800.0f);
    }
    float lp_c = OnePoleCoefficient(kSampleRate / (6.2831853f * lp_hz));
    float hp_c = OnePoleCoefficient(kSampleRate / (6.2831853f * hp_hz));

    float dry_gain, wet_gain, dry_end, wet_end;
    EqualPower(mix_, &dry_gain, &wet_gain);
    EqualPower(mix, &dry_end, &wet_end);
    float dry_step = (dry_end - dry_gain) * inverse_size;
    float wet_step = (wet_end - wet_gain) * inverse_size;
    mix_ = mix;

    const float* bl = buffer_[0];
    const float* br = buffer_[1];
    for (size_t n = 0; n < size; ++n) {
      buffer_[0][write_] = io[n].l;
      buffer_[1][write_] = io[n].r;
      dry_gain += dry_step;
      wet_gain += wet_step;
      float wl, wr;
      if (voices == 1) {
        delay_[0] += step[0];
        delay_[3] += step[3];
        wl = ReadFractional(bl, mask, write_, delay_[0]);
        wr = ReadFractional(br, mask, write_, delay_[3]);
      } else {
        float t[6];
        for (int i = 0; i < 6; ++i) {
          delay_[i] += step[i];
          t[i] = ReadFractional(i < 3 ? bl : br, mask, write_, delay_[i]);
        }
        wl = 0.5f * (t[0] + 0.7f * t[1] + 0.5f * t[2]);
        wr = 0.5f * (t[3] + 0.7f * t[4] + 0.5f * t[5]);
      }
      hp_[0] += hp_c * (wl - hp_[0]);
      lp_[0] += lp_c * ((wl - hp_[0]) - lp_[0]);
      hp_[1] += hp_c * (wr - hp_[1]);
      lp_[1] += lp_c * ((wr - hp_[1]) - lp_[1]);
      io[n].l = io[n].l * dry_gain + lp_[0] * wet_gain;
      io[n].r = io[n].r * dry_gain + lp_[1] * wet_gain;
      write_ = (write_ + 1) & mask;
    }
  }

 private:
  // Triangle LFO from a phase in cycles, -1..1.
  static inline float Triangle(float phase) {
    float t = 4.0f * phase;
    if (t < 1.0f) return t;
    if (t < 3.0f) return 2.0f - t;
    return t - 4.0f;
  }

  float* buffer_[2];
  size_t write_;
  float slow_phase_;
  float fast_phase_;
  float delay_[6];
  float lp_[2];
  float hp_[2];
  float mix_;

  DISALLOW_COPY_AND_ASSIGN(Chorus);
};

}  // namespace poly4

#endif  // POLY4_DSP_CHORUS_H_
