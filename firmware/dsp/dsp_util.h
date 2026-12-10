// Poly-4 — small DSP helpers (MIT License).

#ifndef POLY4_DSP_DSP_UTIL_H_
#define POLY4_DSP_DSP_UTIL_H_

#include "stmlib/stmlib.h"
#include "stmlib/dsp/units.h"

#include <cmath>

#include "poly4/resources.h"

namespace poly4 {

const float kSampleRate = 32000.0f;
const size_t kBlockSize = 32;

struct StereoFrame {
  float l;
  float r;
};

// RAM copy of the sine table (CCM on the module: zero wait states, while a
// random read from flash costs 5 cycles on a cache miss).
extern float lut_sine_ram[kSineLutSize + 1];
void InitSineTable();

// Sine from a 32-bit phase, linearly interpolated 1024-point table.
inline float Sine(uint32_t phase) {
  uint32_t i = phase >> 22;
  float f = static_cast<float>(phase & 0x3fffff) * (1.0f / 4194304.0f);
  float a = lut_sine_ram[i];
  float b = lut_sine_ram[i + 1];
  return a + (b - a) * f;
}

// Same, for a phase expressed as a float in cycles (any value).
inline float SineF(float phase) {
  phase -= static_cast<float>(static_cast<int32_t>(phase));
  if (phase < 0.0f) phase += 1.0f;
  float x = phase * static_cast<float>(kSineLutSize);
  int32_t i = static_cast<int32_t>(x);
  float f = x - static_cast<float>(i);
  float a = lut_sine_ram[i];
  float b = lut_sine_ram[i + 1];
  return a + (b - a) * f;
}

inline uint32_t HzToPhaseIncrement(float hz) {
  if (hz < 0.0f) hz = 0.0f;
  if (hz > 15000.0f) hz = 15000.0f;
  return static_cast<uint32_t>(hz * (4294967296.0f / kSampleRate));
}

inline float MidiToHz(float midi) {
  float semitones = midi - 69.0f;
  CONSTRAIN(semitones, -120.0f, 120.0f);
  return 440.0f * stmlib::SemitonesToRatio(semitones);
}

// Headroom probes (host builds with -DPOLY4_PROBES only, see
// poly4/test/headroom_test.cc): peak |x| at each saturator input, and a
// switch that makes the saturators linear to measure their distortion.
#ifdef POLY4_PROBES
enum ProbeId { PROBE_DX_CLIP, PROBE_FILTER_SAT, PROBE_LAST };
extern float g_probe_peak[PROBE_LAST];
extern bool g_linear_saturators;
#define POLY4_PROBE(id, x) do { float a_ = (x) < 0.0f ? -(x) : (x); \
    if (a_ > g_probe_peak[id]) g_probe_peak[id] = a_; } while (0)
#define POLY4_LINEAR_SATURATORS(x) if (g_linear_saturators) return (x)
#else
#define POLY4_PROBE(id, x)
#define POLY4_LINEAR_SATURATORS(x)
#endif

// Division-free cubic soft clipper: unity slope at 0, flat beyond |x| = 1.5.
inline float SoftClip(float x) {
  POLY4_LINEAR_SATURATORS(x);
  if (x > 1.5f) return 1.0f;
  if (x < -1.5f) return -1.0f;
  return x * (1.0f - (4.0f / 27.0f) * x * x);
}

// Rounds to the nearest integer (no libm: floorf is a library call on the M4).
inline int32_t RoundToInt(float x) {
  return x >= 0.0f ? static_cast<int32_t>(x + 0.5f)
                   : -static_cast<int32_t>(-x + 0.5f);
}

// log2 approximation (|error| < 2.1e-4), for block-rate use. No libm.
inline float FastLog2(float x) {
  union { float f; uint32_t i; } u;
  u.f = x;
  float exponent = static_cast<float>(static_cast<int32_t>((u.i >> 23) & 0xff) - 127);
  u.i = (u.i & 0x007fffff) | 0x3f800000;  // mantissa in [1, 2)
  float m = u.f;
  // Least-squares quartic fit of log2(m) on [1, 2), |error| < 2.1e-4.
  return exponent - 2.4967738f +
      (4.0283728f + (-2.0810602f + (0.62881573f - 0.079150366f * m) * m) * m) * m;
}

// 2^x for any |x| < 126 (no libm; relative error < 8e-5). Block-rate use.
inline float FastExp2(float x) {
  CONSTRAIN(x, -126.0f, 126.0f);
  int32_t i = static_cast<int32_t>(x);
  if (x < static_cast<float>(i)) --i;
  float f = x - static_cast<float>(i);
  float p = 1.0f + f * (0.69314718f + f * (0.24022651f + f * (0.05550411f +
      f * (0.00961813f + f * 0.00133336f))));
  union { float f; int32_t i; } u;
  u.f = p;
  u.i += i << 23;
  return u.f;
}

// Exponential map from a 0..1 control to [min, max] (any ratio).
inline float ExpMap(float x, float min, float max) {
  return min * FastExp2(x * FastLog2(max / min));
}

// Smooth saturator, tanh-like (Pade 3/2), unity slope at 0, +-1 beyond 3.
inline float SoftSat(float x) {
  POLY4_LINEAR_SATURATORS(x);
  if (x > 3.0f) return 1.0f;
  if (x < -3.0f) return -1.0f;
  float x2 = x * x;
  return x * (27.0f + x2) / (27.0f + 9.0f * x2);
}

// Linear up to the knee, then a smooth bend to +-1: transparent below
// |x| = knee (no distortion at all), soft above.
inline float KneeClip(float x, float knee) {
  POLY4_LINEAR_SATURATORS(x);
  float a = x >= 0.0f ? x : -x;
  if (a <= knee) return x;
  float range = 1.0f - knee;
  float y = knee + range * SoftSat((a - knee) / range);
  return x >= 0.0f ? y : -y;
}

// Stereo DC blocker: one pole at 10 Hz, in place. For engines whose output
// can carry DC (1:1 FM, DX7 feedback operators): DC thumps when notes start
// and stop, and eats headroom.
class DcBlocker {
 public:
  void Init() {
    x_[0] = x_[1] = y_[0] = y_[1] = 0.0f;
  }
  // R = 1 - 2 pi 10 Hz / 32 kHz.
  static inline float coefficient() { return 0.99803650f; }
  void Process(StereoFrame* io, size_t size) {
    const float r = coefficient();
    float xl = x_[0], yl = y_[0], xr = x_[1], yr = y_[1];
    for (size_t n = 0; n < size; ++n) {
      yl = io[n].l - xl + r * yl;
      xl = io[n].l;
      yr = io[n].r - xr + r * yr;
      xr = io[n].r;
      io[n].l = yl;
      io[n].r = yr;
    }
    x_[0] = xl; y_[0] = yl; x_[1] = xr; y_[1] = yr;
  }
 private:
  float x_[2];
  float y_[2];
};

// One-pole lowpass coefficient for a given time constant in samples:
// 1 - exp(-1 / t), with exp computed through the pitch-ratio tables.
inline float OnePoleCoefficient(float time_in_samples) {
  if (time_in_samples < 1.0f) return 1.0f;
  float x = 1.0f / time_in_samples;
  if (x < 0.1f) {
    return x * (1.0f - 0.5f * x * (1.0f - x * (1.0f / 3.0f)));  // series
  }
  return 1.0f - stmlib::SemitonesToRatio(-12.0f * 1.44269504f * x);
}

// Equal-power crossfade gains for a 0..1 mix (dry, wet).
inline void EqualPower(float mix, float* dry, float* wet) {
  CONSTRAIN(mix, 0.0f, 1.0f);
  *dry = SineF(0.25f + 0.25f * mix);
  *wet = SineF(0.25f * mix);
}

}  // namespace poly4

#endif  // POLY4_DSP_DSP_UTIL_H_
