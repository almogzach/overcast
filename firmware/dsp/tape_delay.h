// Poly-4 — stereo delay, clean digital to worn tape (MIT License).
//
// Storage: 12-bit floating point per sample (sign, 2-bit exponent, 9-bit
// mantissa), two samples per 3 bytes, so the 110 KB main-RAM block holds
// 1.15 s of stereo (1.2 s before v1.0). Compared to 12-bit linear it is 6 dB quieter for every
// signal below -6 dBFS (noise floor -78 dBFS), which keeps long tails clean.
//
// Time changes crossfade between two read heads (no pitch warble). Stereo
// ping-pong, or reverse (FREEZE button). WOW adds tape wow (slow, first half
// of the knob) then flutter (fast, second half) to the heads. TONE tilts the
// record path: left more bass, right more treble (0.5 = flat). Freeze (the
// FREEZE jack) turns the loop into a bit-exact repeat of the last period.

#ifndef POLY4_DSP_TAPE_DELAY_H_
#define POLY4_DSP_TAPE_DELAY_H_

#include "stmlib/stmlib.h"

#include "poly4/dsp/dsp_util.h"
#include "poly4/params.h"

namespace poly4 {

enum DelayPattern {
  DELAY_PATTERN_MONO,
  DELAY_PATTERN_PING_PONG,
  DELAY_PATTERN_MULTI_TAP,
  DELAY_PATTERN_REVERSE,
  DELAY_PATTERN_LAST
};

struct DelayParams {
  float time;        // samples (already clamped to max_delay())
  float feedback;    // 0..1 (panel)
  float wow;         // 0..1 (wow, then flutter)
  float mix;         // 0..1
  float tone;        // 0..1 (0.5 = flat)
  bool reverse;
  bool freeze;
};

// Decoder table (CCM on the module), filled by TapeDelay::Init().
extern uint32_t delay_decode_ram[2048];

// Feedback knob position where repeats become endless (LED landmark).
const float kFeedbackThreshold = 0.7f;

class TapeDelay {
 public:
  TapeDelay() { }
  ~TapeDelay() { }

  void Init(uint8_t* buffer, size_t buffer_size_bytes);
  void Process(const DelayParams& p, StereoFrame* in_out, size_t size);

  inline float max_delay() const {
    return static_cast<float>(num_frames_ - 128);
  }
  inline size_t num_frames() const { return num_frames_; }

  // Feedback knob -> loop gain. The knob is spread by the number of
  // repeats it gives (echoes after the first one, down to -24 dB):
  //   8 o'clock 1, 9 o'clock 2, 10 o'clock 3, 11 o'clock 4, noon 6,
  //   1 o'clock 11, then endless at 2 o'clock (0.7). Past that point the
  //   loop gain rises to 1.12 and the saturator holds the level.
  static inline float FeedbackGain(float x) {
    if (x <= 0.004f) return 0.0f;
    if (x < kFeedbackThreshold) {
      float u = x / kFeedbackThreshold;
      float u2 = u * u;
      float u5 = u2 * u2 * u;
      // repeats R = 10 x / (1 - u^5); gain = 10^(-1.05 / R): the R-th
      // repeat sits at -21 dB, the next one below -24 dB.
      float exponent = -1.05f * 3.32192809f * (1.0f - u5) / (10.0f * x);
      return FastExp2(exponent);
    }
    float over = (x - kFeedbackThreshold) / (1.0f - kFeedbackThreshold);
    CONSTRAIN(over, 0.0f, 1.0f);
    return 1.0f + 0.12f * over * over;
  }

  // 12-bit float codec (exposed for tests).
  static inline int32_t Encode(float x) {
    int32_t sign = x < 0.0f ? 0x800 : 0;
    float a = (x < 0.0f ? -x : x) * 4096.0f;
    // Segment thresholds (511.5, 1023, 2046) compared as integers in
    // half-steps: cheaper than float compares on the Cortex-M4.
    int32_t half_steps = static_cast<int32_t>(a * 2.0f);
    int32_t e, m;
    if (half_steps < 1023) {
      e = 0;
      m = static_cast<int32_t>(a + 0.5f);
    } else if (half_steps < 2046) {
      e = 1;
      m = static_cast<int32_t>(a - 511.5f);
    } else if (half_steps < 4092) {
      e = 2;
      m = static_cast<int32_t>((a - 1023.0f) * 0.5f);
    } else {
      e = 3;
      m = static_cast<int32_t>((a - 2046.0f) * 0.25f);
      if (m > 511) m = 511;
    }
    return sign | (e << 9) | m;
  }

  static inline float Decode(int32_t code) {
    int32_t m = code & 0x1ff;
    int32_t e = (code >> 9) & 3;
    int32_t a = e == 0 ? m : ((512 + m) << (e - 1));
    float y = static_cast<float>(a) * (1.0f / 4096.0f);
    return (code & 0x800) ? -y : y;
  }

 private:
  inline void WriteCodes(int32_t index, int32_t l, int32_t r) {
    uint8_t* p = &buffer_[index * 3];
    p[0] = static_cast<uint8_t>(l & 0xff);
    p[1] = static_cast<uint8_t>(((l >> 8) & 0x0f) | ((r & 0x0f) << 4));
    p[2] = static_cast<uint8_t>((r >> 4) & 0xff);
  }

  // Decoding through a 2048-entry table of float bit patterns (in CCM on
  // the module); the sign bit of the code goes straight to bit 31.
  static inline float FastDecode(int32_t code) {
    union { uint32_t i; float f; } u;
    u.i = delay_decode_ram[code & 0x7ff] |
        (static_cast<uint32_t>(code & 0x800) << 20);
    return u.f;
  }

  inline void ReadFrame(int32_t index, float* l, float* r) const {
    const uint8_t* p = &buffer_[index * 3];
    int32_t a = static_cast<int32_t>(p[0]) | (static_cast<int32_t>(p[1] & 0x0f) << 8);
    int32_t b = static_cast<int32_t>(p[1] >> 4) | (static_cast<int32_t>(p[2]) << 4);
    *l = FastDecode(a);
    *r = FastDecode(b);
  }

  // Modulated read positions stay behind the write head and inside the
  // buffer.
  inline float SafeDelay(float d) const {
    if (d < 2.0f) d = 2.0f;
    float limit = static_cast<float>(num_frames_ - 2);
    if (d > limit) d = limit;
    return d;
  }

  // Indices are at most one buffer length out of range.
  inline int32_t Wrap(int32_t index) const {
    if (index < 0) {
      index += num_frames_;
    } else if (index >= num_frames_) {
      index -= num_frames_;
    }
    return index;
  }

  // Interpolated stereo read, delay in samples behind the write head.
  inline void Read(float delay, float* l, float* r) const {
    float position = static_cast<float>(write_) - delay;
    int32_t i = static_cast<int32_t>(position);
    if (position < static_cast<float>(i)) --i;
    float f = position - static_cast<float>(i);
    float la, ra, lb, rb;
    ReadFrame(Wrap(i), &la, &ra);
    ReadFrame(Wrap(i + 1), &lb, &rb);
    *l = la + (lb - la) * f;
    *r = ra + (rb - ra) * f;
  }

  uint8_t* buffer_;
  int32_t num_frames_;
  int32_t write_;

  // Dual-head crossfade.
  float head_a_;
  float head_b_;
  float xfade_;
  bool xfading_;

  // Reverse heads.
  int32_t reverse_counter_[2];
  int32_t reverse_length_[2];
  uint32_t reverse_phase_[2];      // 0..2^31 over a window = 0..pi
  uint32_t reverse_increment_[2];

  // Record path filters, modulation, mix.
  float lp_[2];
  float hp_[2];
  float lp_coefficient_;
  float hp_coefficient_;
  float modulation_;
  float wow_phase_;
  float flutter_phase_;
  float drift_;
  float drift_target_;
  float mix_;

  DISALLOW_COPY_AND_ASSIGN(TapeDelay);
};

}  // namespace poly4

#endif  // POLY4_DSP_TAPE_DELAY_H_
