// Poly-4 — plate reverb (MIT License).
//
// The Lexicon-style plate described by Jon Dattorro ("Effect Design, Part 1:
// Reverberator and Other Filters", J. Audio Eng. Soc. 45(9), 1997): mono
// input through a band-limiting low-pass and four input diffusers into a
// figure-of-eight tank (two modulated all-passes, damping, decay all-passes),
// stereo output from fourteen taps. Lines are stored as 16-bit integers in
// CCM (45 KB); all arithmetic is float.
//
// Controls: decay (RT60 0.8 .. 20 s), pre-delay (0 .. 120 ms), tone (one
// knob: left of noon the tank gets darker, down to 1.2 kHz; right of noon it
// opens up to 16 kHz and the input low cut rises to 600 Hz), modulation
// (all-pass excursion), freeze (infinite decay, input muted).

#ifndef POLY4_DSP_PLATE_REVERB_H_
#define POLY4_DSP_PLATE_REVERB_H_

#include "stmlib/stmlib.h"
#include "stmlib/dsp/filter.h"

#include "poly4/dsp/dsp_util.h"

namespace poly4 {

const int32_t kPredelaySize = 4096;  // int16, 128 ms (8 KB, CCM)

// Line lengths in samples: Dattorro's tank scaled to 0.72 (prime lengths,
// loop 0.49 s at 32 kHz), so that every line fits one 16384-sample circular
// buffer addressed with a mask. All lines share one write pointer (as in the
// Mutable Instruments FxEngine): line i is written at pos + base_i and read
// at pos + base_i + delay.
const int32_t kPlateExcursionMargin = 26;
const int32_t kLenIn1 = 101;
const int32_t kLenIn2 = 79;
const int32_t kLenIn3 = 271;
const int32_t kLenIn4 = 199;
const int32_t kModLeft = 487;
const int32_t kLenLMod = kModLeft + kPlateExcursionMargin;
const int32_t kLenLDelay1 = 3203;
const int32_t kLenLAp = 1297;
const int32_t kLenLDelay2 = 2677;
const int32_t kModRight = 653;
const int32_t kLenRMod = kModRight + kPlateExcursionMargin;
const int32_t kLenRDelay1 = 3037;
const int32_t kLenRAp = 1913;
const int32_t kLenRDelay2 = 2273;

const int32_t kBaseIn1 = 0;
const int32_t kBaseIn2 = kBaseIn1 + kLenIn1 + 1;
const int32_t kBaseIn3 = kBaseIn2 + kLenIn2 + 1;
const int32_t kBaseIn4 = kBaseIn3 + kLenIn3 + 1;
const int32_t kBaseLMod = kBaseIn4 + kLenIn4 + 1;
const int32_t kBaseLDelay1 = kBaseLMod + kLenLMod + 1;
const int32_t kBaseLAp = kBaseLDelay1 + kLenLDelay1 + 1;
const int32_t kBaseLDelay2 = kBaseLAp + kLenLAp + 1;
const int32_t kBaseRMod = kBaseLDelay2 + kLenLDelay2 + 1;
const int32_t kBaseRDelay1 = kBaseRMod + kLenRMod + 1;
const int32_t kBaseRAp = kBaseRDelay1 + kLenRDelay1 + 1;
const int32_t kBaseRDelay2 = kBaseRAp + kLenRAp + 1;
const int32_t kPlateUsed = kBaseRDelay2 + kLenRDelay2 + 1;
const int32_t kPlateBufferSize = 16384;  // int16 (32 KB, CCM)
const int32_t kPlateMask = kPlateBufferSize - 1;
static_assert(kPlateUsed <= kPlateBufferSize, "plate lines do not fit");

// IEEE half-precision storage: hardware conversion on the Cortex-M4
// (VCVTB, -mfp16-format=ieee), bit-exact software conversion on the host.
#if defined(__ARM_FP16_FORMAT_IEEE)
typedef __fp16 Half;
inline float HalfToFloat(Half h) { return h; }
inline Half FloatToHalf(float x) { return x; }
#else
typedef uint16_t Half;
inline float HalfToFloat(Half h) {
  uint32_t sign = (h & 0x8000u) << 16;
  int32_t exponent = (h >> 10) & 0x1f;
  uint32_t mantissa = h & 0x3ffu;
  union { uint32_t i; float f; } u;
  if (exponent == 0) {
    float m = static_cast<float>(mantissa) * (1.0f / 16777216.0f);  // 2^-24
    return sign ? -m : m;
  } else if (exponent == 31) {
    u.i = sign | 0x7f800000u | (mantissa << 13);
  } else {
    u.i = sign | (static_cast<uint32_t>(exponent - 15 + 127) << 23) |
        (mantissa << 13);
  }
  return u.f;
}
inline Half FloatToHalf(float x) {
  union { uint32_t i; float f; } u;
  u.f = x;
  uint32_t sign = (u.i >> 16) & 0x8000u;
  int32_t exponent = static_cast<int32_t>((u.i >> 23) & 0xff) - 127 + 15;
  uint32_t mantissa = u.i & 0x7fffffu;
  if (exponent >= 31) return static_cast<Half>(sign | 0x7c00u);
  if (exponent <= 0) {
    if (exponent < -10) return static_cast<Half>(sign);
    mantissa |= 0x800000u;
    int shift = 14 - exponent;
    uint32_t half = mantissa >> shift;
    uint32_t rest = mantissa & ((1u << shift) - 1);
    uint32_t mid = 1u << (shift - 1);
    if (rest > mid || (rest == mid && (half & 1))) ++half;
    return static_cast<Half>(sign | half);
  }
  uint32_t half = (static_cast<uint32_t>(exponent) << 10) | (mantissa >> 13);
  uint32_t rest = mantissa & 0x1fffu;
  if (rest > 0x1000u || (rest == 0x1000u && (half & 1))) ++half;
  return static_cast<Half>(sign | half);
}
#endif

struct ReverbParams {
  float decay;       // 0..1
  float predelay;    // 0..1
  float tone;        // 0..1: dark (high cut) <- 0.5 -> thin (low cut)
  float modulation;  // 0..1
  bool freeze;
};

class PlateReverb {
 public:
  PlateReverb() { }
  ~PlateReverb() { }

  void Init(int16_t* buffer, int16_t* predelay_buffer);

  // in: stereo (summed to mono at the input). out: stereo wet signal.
  void Process(const ReverbParams& p, const StereoFrame* in, StereoFrame* out,
               size_t size);

  // RT60 (seconds) for a decay setting.
  static inline float DecaySeconds(float x) { return ExpMap(x, 0.8f, 20.0f); }

 private:
  Half* buffer_;
  int32_t pos_;
  Half* predelay_;
  int32_t predelay_write_;
  float predelay_samples_;

  float low_cut_state_[2];
  float low_cut_g_;
  float low_cut_h_;
  float bandwidth_state_;
  float damping_state_[2];
  float tail_[2];
  float lfo_phase_;
  float excursion_;
  float decay_;
  float damping_;
  float bandwidth_;
  float input_gain_;
  float output_gain_;
  float previous_output_gain_;

  DISALLOW_COPY_AND_ASSIGN(PlateReverb);
};

}  // namespace poly4

#endif  // POLY4_DSP_PLATE_REVERB_H_
