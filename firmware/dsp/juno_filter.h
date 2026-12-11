// Poly-4 — Juno-style 4-pole low-pass filter (MIT License).
//
// Four identical one-pole OTA stages (24 dB/oct, IR3109 topology) with a
// global resonance loop, solved with zero-delay feedback (topology-preserving
// transform, Zavalishin). Light fixed resonance gives the soft Juno "glow"
// at the cutoff without ever ringing; the passband gain is compensated so
// the bass stays full. A gentle saturator at the cascade input rounds off
// peaks; it is part of the v0.9 engines' character (beta 6 lowered it to
// 0.12 for every engine and the Strings and Choir turned muddy: keep 0.35,
// and give quieter or cleaner signals their own headroom before the filter
// instead, as the DX7 does). Coefficients are interpolated per
// sample, so cutoff sweeps have no stepping.

#ifndef POLY4_DSP_JUNO_FILTER_H_
#define POLY4_DSP_JUNO_FILTER_H_

#include "stmlib/stmlib.h"

#include "poly4/dsp/dsp_util.h"

namespace poly4 {

const float kJunoResonance = 1.2f;   // loop gain (self-oscillation at 4)
const float kJunoDrive = 0.35f;      // saturator scale (lower = cleaner)
const float kJunoMaxCutoff = 0.45f;  // x sample rate

class JunoFilter {
 public:
  JunoFilter() { }
  ~JunoFilter() { }

  void Init() {
    for (int c = 0; c < 2; ++c) {
      for (int i = 0; i < 4; ++i) s_[c][i] = 0.0f;
    }
    Coefficients(1000.0f, &G_, &inverse_);
  }

  // Filters a stereo block in place. The cutoff (Hz) is reached at the end
  // of the block, linearly interpolated from the previous block's value.
  void Process(StereoFrame* io, size_t size, float cutoff_hz) {
    float G_end, inverse_end;
    Coefficients(cutoff_hz, &G_end, &inverse_end);
    float step = 1.0f / static_cast<float>(size);
    float G_step = (G_end - G_) * step;
    float inverse_step = (inverse_end - inverse_) * step;
    float G = G_;
    float inverse = inverse_;
    const float k = kJunoResonance;
    const float compensation = 1.0f + kJunoResonance;
    const float drive = kJunoDrive;
    const float drive_inverse = 1.0f / kJunoDrive;
    float s0l = s_[0][0], s1l = s_[0][1], s2l = s_[0][2], s3l = s_[0][3];
    float s0r = s_[1][0], s1r = s_[1][1], s2r = s_[1][2], s3r = s_[1][3];
    for (size_t n = 0; n < size; ++n) {
      G += G_step;
      inverse += inverse_step;
      float B = 1.0f - G;  // 1 / (1 + g)
      float G2 = G * G;
      float G3 = G2 * G;
      // Left.
      {
        float S = B * (G3 * s0l + G2 * s1l + G * s2l + s3l);
        float u = (io[n].l * compensation - k * S) * inverse;
        POLY4_PROBE(PROBE_FILTER_SAT, u);
        u = SoftSat(u * drive) * drive_inverse;
        float v = (u - s0l) * G; float y0 = v + s0l; s0l = y0 + v;
        v = (y0 - s1l) * G; float y1 = v + s1l; s1l = y1 + v;
        v = (y1 - s2l) * G; float y2 = v + s2l; s2l = y2 + v;
        v = (y2 - s3l) * G; float y3 = v + s3l; s3l = y3 + v;
        io[n].l = y3;
      }
      // Right.
      {
        float S = B * (G3 * s0r + G2 * s1r + G * s2r + s3r);
        float u = (io[n].r * compensation - k * S) * inverse;
        POLY4_PROBE(PROBE_FILTER_SAT, u);
        u = SoftSat(u * drive) * drive_inverse;
        float v = (u - s0r) * G; float y0 = v + s0r; s0r = y0 + v;
        v = (y0 - s1r) * G; float y1 = v + s1r; s1r = y1 + v;
        v = (y1 - s2r) * G; float y2 = v + s2r; s2r = y2 + v;
        v = (y2 - s3r) * G; float y3 = v + s3r; s3r = y3 + v;
        io[n].r = y3;
      }
    }
    s_[0][0] = s0l; s_[0][1] = s1l; s_[0][2] = s2l; s_[0][3] = s3l;
    s_[1][0] = s0r; s_[1][1] = s1r; s_[1][2] = s2r; s_[1][3] = s3r;
    G_ = G_end;
    inverse_ = inverse_end;
  }

 private:
  static void Coefficients(float cutoff_hz, float* G, float* inverse) {
    float f = cutoff_hz / kSampleRate;
    CONSTRAIN(f, 0.0005f, kJunoMaxCutoff);
    // g = tan(pi f): f / 2 cycles of a sine over its cosine.
    float g = SineF(0.5f * f) / SineF(0.5f * f + 0.25f);
    float stage = g / (1.0f + g);
    float G2 = stage * stage;
    *G = stage;
    *inverse = 1.0f / (1.0f + kJunoResonance * G2 * G2);
  }

  float s_[2][4];
  float G_;
  float inverse_;

  DISALLOW_COPY_AND_ASSIGN(JunoFilter);
};

}  // namespace poly4

#endif  // POLY4_DSP_JUNO_FILTER_H_
