// Rain — Overcast's Juno-style 4-pole low-pass filter, one channel
// (MIT License).
//
// Same filter as poly4/dsp/juno_filter.h (four one-pole stages, global
// resonance loop, zero-delay feedback, gentle input saturator at Overcast's
// drive), for lanes whose sound is mono before it is panned (DX7 lanes): half
// the cost of the stereo filter.

#ifndef RAIN_DSP_MONO_JUNO_FILTER_H_
#define RAIN_DSP_MONO_JUNO_FILTER_H_

#include "stmlib/stmlib.h"

#include "poly4/dsp/dsp_util.h"
#include "poly4/dsp/juno_filter.h"

namespace rain {

class MonoJunoFilter {
 public:
  MonoJunoFilter() { }
  ~MonoJunoFilter() { }

  void Init() {
    for (int i = 0; i < 4; ++i) s_[i] = 0.0f;
    Coefficients(1000.0f, &G_, &inverse_);
  }

  void Process(float* io, size_t size, float cutoff_hz) {
    float G_end, inverse_end;
    Coefficients(cutoff_hz, &G_end, &inverse_end);
    float step = 1.0f / static_cast<float>(size);
    float G_step = (G_end - G_) * step;
    float inverse_step = (inverse_end - inverse_) * step;
    float G = G_;
    float inverse = inverse_;
    const float k = poly4::kJunoResonance;
    const float compensation = 1.0f + poly4::kJunoResonance;
    const float drive = poly4::kJunoDrive;
    const float drive_inverse = 1.0f / poly4::kJunoDrive;
    float s0 = s_[0], s1 = s_[1], s2 = s_[2], s3 = s_[3];
    for (size_t n = 0; n < size; ++n) {
      G += G_step;
      inverse += inverse_step;
      float B = 1.0f - G;
      float G2 = G * G;
      float G3 = G2 * G;
      float S = B * (G3 * s0 + G2 * s1 + G * s2 + s3);
      float u = (io[n] * compensation - k * S) * inverse;
      u = poly4::SoftSat(u * drive) * drive_inverse;
      float v = (u - s0) * G; float y0 = v + s0; s0 = y0 + v;
      v = (y0 - s1) * G; float y1 = v + s1; s1 = y1 + v;
      v = (y1 - s2) * G; float y2 = v + s2; s2 = y2 + v;
      v = (y2 - s3) * G; float y3 = v + s3; s3 = y3 + v;
      io[n] = y3;
    }
    s_[0] = s0; s_[1] = s1; s_[2] = s2; s_[3] = s3;
    G_ = G_end;
    inverse_ = inverse_end;
  }

 private:
  static void Coefficients(float cutoff_hz, float* G, float* inverse) {
    float f = cutoff_hz / poly4::kSampleRate;
    CONSTRAIN(f, 0.0005f, poly4::kJunoMaxCutoff);
    float g = poly4::SineF(0.5f * f) / poly4::SineF(0.5f * f + 0.25f);
    float stage = g / (1.0f + g);
    float G2 = stage * stage;
    *G = stage;
    *inverse = 1.0f / (1.0f + poly4::kJunoResonance * G2 * G2);
  }

  float s_[4];
  float G_;
  float inverse_;

  DISALLOW_COPY_AND_ASSIGN(MonoJunoFilter);
};

}  // namespace rain

#endif  // RAIN_DSP_MONO_JUNO_FILTER_H_
