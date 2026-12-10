// Poly-4 — plate reverb (MIT License). See plate_reverb.h.

#include "poly4/dsp/plate_reverb.h"

#include <cmath>
#include <cstring>

namespace poly4 {

using namespace stmlib;

static const float kModDelayLeft = static_cast<float>(kModLeft);
static const float kModDelayRight = static_cast<float>(kModRight);
static const float kInputDiffusion1 = 0.75f;
static const float kInputDiffusion2 = 0.625f;
static const float kDecayDiffusion1 = -0.70f;
static const float kDecayDiffusion2 = 0.50f;
static const float kOutputGain = 0.6f;
// Tone knob -> tank damping corner: 1.2 kHz (left) .. 8 kHz (noon) ..
// 16 kHz (right, open).
static inline float ToneHighCut(float tone) {
  if (tone < 0.5f) return ExpMap(tone * 2.0f, 1200.0f, 8000.0f);
  return ExpMap((tone - 0.5f) * 2.0f, 8000.0f, 16000.0f);
}

// Full figure-of-eight loop length.
static const float kLoopSeconds = static_cast<float>(
    kModLeft + kLenLDelay1 + kLenLAp + kLenLDelay2 +
    kModRight + kLenRDelay1 + kLenRAp + kLenRDelay2) / kSampleRate;

void PlateReverb::Init(int16_t* buffer, int16_t* predelay_buffer) {
  buffer_ = reinterpret_cast<Half*>(buffer);
  pos_ = 0;
  memset(buffer, 0, sizeof(int16_t) * kPlateBufferSize);  // +0.0
  predelay_ = reinterpret_cast<Half*>(predelay_buffer);
  memset(predelay_, 0, sizeof(int16_t) * kPredelaySize);
  predelay_write_ = 0;
  predelay_samples_ = 1.0f;
  low_cut_state_[0] = low_cut_state_[1] = 0.0f;
  low_cut_g_ = 0.002f;
  low_cut_h_ = 1.0f;
  bandwidth_state_ = 0.0f;
  damping_state_[0] = damping_state_[1] = 0.0f;
  tail_[0] = tail_[1] = 0.0f;
  lfo_phase_ = 0.0f;
  excursion_ = 8.0f;
  decay_ = 0.5f;
  damping_ = 1.0f;
  bandwidth_ = 1.0f;
  input_gain_ = 0.5f;
  output_gain_ = previous_output_gain_ = kOutputGain;
}

void PlateReverb::Process(const ReverbParams& p, const StereoFrame* in,
                          StereoFrame* out, size_t size) {
  // --- Block-rate coefficients --------------------------------------------
  float target_decay;
  float target_damping;     // one-pole coefficient (1 = open)
  float target_input_gain;
  if (p.freeze) {
    target_decay = 1.0f;
    target_damping = 1.0f;
    target_input_gain = 0.0f;
  } else {
    // The modulated all-passes lose a little treble on every pass: aim
    // longer as the decay grows so the measured RT60 matches the knob.
    float rt60 = DecaySeconds(p.decay);
    rt60 *= 1.0f + 0.07f * FastExp2(0.35f * FastLog2(rt60));
    // The signal meets the decay gain four times per figure-of-eight loop
    // (cross-feed and after the damping, in each half):
    // decay^(4 t / loop) = 1e-3 at t = rt60.
    target_decay = FastExp2(-3.0f * 3.32192809f * kLoopSeconds / (4.0f * rt60));
    CONSTRAIN(target_decay, 0.0f, 0.9995f);
    float damping_hz = ToneHighCut(p.tone);
    target_damping = OnePoleCoefficient(kSampleRate / (6.2831853f * damping_hz));
    target_input_gain = 0.5f;
    // A longer tail builds up more energy (+12 dB from 0.8 s to 20 s);
    // half of that is compensated so the MIX knob keeps its balance.
    output_gain_ = kOutputGain * FastExp2(-0.2126f * FastLog2(rt60 * (1.0f / 4.3f)));
  }
  // Input bandwidth follows the high cut, an octave and a half above it.
  float bandwidth_hz = ToneHighCut(p.tone) * 2.8f;
  if (bandwidth_hz > 16000.0f) bandwidth_hz = 16000.0f;
  float target_bandwidth = OnePoleCoefficient(
      kSampleRate / (6.2831853f * bandwidth_hz));
  // Low cut: 2-pole (Butterworth) high-pass, 20 .. 600 Hz.
  float low_cut_f = (p.tone > 0.5f
      ? ExpMap((p.tone - 0.5f) * 2.0f, 20.0f, 600.0f) : 20.0f) / kSampleRate;
  low_cut_g_ = SineF(0.5f * low_cut_f) / SineF(0.5f * low_cut_f + 0.25f);
  low_cut_h_ = 1.0f / (1.0f + 1.41421356f * low_cut_g_ + low_cut_g_ * low_cut_g_);

  float inverse_size = 1.0f / static_cast<float>(size);
  float output_gain = previous_output_gain_;
  float output_gain_step = (output_gain_ - previous_output_gain_) * inverse_size;
  previous_output_gain_ = output_gain_;
  float decay = decay_;
  float decay_step = (target_decay - decay_) * inverse_size;
  float damping = damping_;
  float damping_step = (target_damping - damping_) * inverse_size;
  float bandwidth = bandwidth_;
  float bandwidth_step = (target_bandwidth - bandwidth_) * inverse_size;
  float input_gain = input_gain_;
  float input_gain_step = (target_input_gain - input_gain_) * inverse_size;
  decay_ = target_decay;
  damping_ = target_damping;
  bandwidth_ = target_bandwidth;
  input_gain_ = target_input_gain;

  // Modulation: two quadrature LFOs (0.5 .. 1.1 Hz), excursion 1 .. 24
  // samples, interpolated across the block.
  // Freeze stops the modulation (slowly): integer delays are lossless, so
  // the frozen tail holds.
  float excursion_target = p.freeze ? 0.0f : 1.0f + 23.0f * p.modulation;
  float target_excursion = excursion_ + 0.01f * (excursion_target - excursion_);
  float lfo_rate = (0.5f + 0.6f * p.modulation) / kSampleRate;
  float lfo_start = lfo_phase_;
  lfo_phase_ += lfo_rate * static_cast<float>(size);
  if (lfo_phase_ >= 1.0f) lfo_phase_ -= 1.0f;
  float sin_a = SineF(lfo_start);
  float cos_a = SineF(lfo_start + 0.25f);
  float sin_b = SineF(lfo_phase_);
  float cos_b = SineF(lfo_phase_ + 0.25f);
  float mod_l = kModDelayLeft + excursion_ * sin_a;
  float mod_r = kModDelayRight + excursion_ * cos_a;
  float mod_l_step = (kModDelayLeft + target_excursion * sin_b - mod_l) *
      inverse_size;
  float mod_r_step = (kModDelayRight + target_excursion * cos_b - mod_r) *
      inverse_size;
  excursion_ = target_excursion;

  // Pre-delay (0 .. 120 ms, x^1.5 curve), ramped across the block.
  float x = p.predelay;
  CONSTRAIN(x, 0.0f, 1.0f);
  float target_predelay = 1.0f + x * sqrtf(x) * 0.12f * kSampleRate;
  float predelay = predelay_samples_;
  float predelay_step = (target_predelay - predelay) * inverse_size;
  predelay_samples_ = target_predelay;

  float bw_state = bandwidth_state_;
  float damp_l = damping_state_[0];
  float damp_r = damping_state_[1];

  // Everything the per-sample loop touches lives in locals: stores to the
  // int16 lines would otherwise force the compiler to reload members.
  Half* const buffer = buffer_;
  Half* const predelay_line = predelay_;
  int32_t pos = pos_;
  int32_t predelay_write = predelay_write_;
  float lc_g = low_cut_g_, lc_r = 1.41421356f, lc_h = low_cut_h_;
  float lc_s1 = low_cut_state_[0], lc_s2 = low_cut_state_[1];

  #define READ(offset) HalfToFloat(buffer[(pos + (offset)) & kPlateMask])
  #define WRITE(base, x) buffer[(pos + (base)) & kPlateMask] = FloatToHalf(x)

  for (size_t n = 0; n < size; ++n) {
    decay += decay_step;
    damping += damping_step;
    bandwidth += bandwidth_step;
    input_gain += input_gain_step;
    mod_l += mod_l_step;
    mod_r += mod_r_step;
    predelay += predelay_step;

    // Pre-delay (mono, 16 bit).
    float mono = 0.5f * (in[n].l + in[n].r) * input_gain;
    predelay_line[predelay_write] = FloatToHalf(mono);
    float read = static_cast<float>(predelay_write) - predelay;
    if (read < 0.0f) read += static_cast<float>(kPredelaySize);
    int32_t ri = static_cast<int32_t>(read);
    float rf = read - static_cast<float>(ri);
    float a = HalfToFloat(predelay_line[ri]);
    float b = HalfToFloat(predelay_line[(ri + 1) & (kPredelaySize - 1)]);
    float x_in = a + (b - a) * rf;
    predelay_write = (predelay_write + 1) & (kPredelaySize - 1);

    // Low cut, bandwidth, input diffusion (all-pass: d = line output,
    // v = x - g d written, y = d + g v).
    {
      float hp = (x_in - lc_r * lc_s1 - lc_g * lc_s1 - lc_s2) * lc_h;
      float bp = lc_g * hp + lc_s1;
      lc_s1 = lc_g * hp + bp;
      float lp = lc_g * bp + lc_s2;
      lc_s2 = lc_g * bp + lp;
      x_in = hp;
    }
    bw_state += bandwidth * (x_in - bw_state);
    float x = bw_state;
    float d, v;
    d = READ(kBaseIn1 + kLenIn1); v = x - kInputDiffusion1 * d;
    WRITE(kBaseIn1, v); x = d + kInputDiffusion1 * v;
    d = READ(kBaseIn2 + kLenIn2); v = x - kInputDiffusion1 * d;
    WRITE(kBaseIn2, v); x = d + kInputDiffusion1 * v;
    d = READ(kBaseIn3 + kLenIn3); v = x - kInputDiffusion2 * d;
    WRITE(kBaseIn3, v); x = d + kInputDiffusion2 * v;
    d = READ(kBaseIn4 + kLenIn4); v = x - kInputDiffusion2 * d;
    WRITE(kBaseIn4, v); x = d + kInputDiffusion2 * v;
    float diffused = x;

    // Tank tails from the previous pass.
    float tail_l = READ(kBaseLDelay2 + kLenLDelay2);
    float tail_r = READ(kBaseRDelay2 + kLenRDelay2);

    // Left half.
    {
      float t = diffused + decay * tail_r;
      int32_t mi = static_cast<int32_t>(mod_l);
      float mf = mod_l - static_cast<float>(mi);
      float m0 = READ(kBaseLMod + mi);
      float m1 = READ(kBaseLMod + mi + 1);
      float delayed = m0 + (m1 - m0) * mf;
      v = t - kDecayDiffusion1 * delayed;
      WRITE(kBaseLMod, v);
      t = delayed + kDecayDiffusion1 * v;
      float y = READ(kBaseLDelay1 + kLenLDelay1);
      WRITE(kBaseLDelay1, t);
      damp_l += damping * (y - damp_l);
      x = damp_l * decay;
      d = READ(kBaseLAp + kLenLAp); v = x - kDecayDiffusion2 * d;
      WRITE(kBaseLAp, v);
      WRITE(kBaseLDelay2, d + kDecayDiffusion2 * v);
    }
    // Right half.
    {
      float t = diffused + decay * tail_l;
      int32_t mi = static_cast<int32_t>(mod_r);
      float mf = mod_r - static_cast<float>(mi);
      float m0 = READ(kBaseRMod + mi);
      float m1 = READ(kBaseRMod + mi + 1);
      float delayed = m0 + (m1 - m0) * mf;
      v = t - kDecayDiffusion1 * delayed;
      WRITE(kBaseRMod, v);
      t = delayed + kDecayDiffusion1 * v;
      float y = READ(kBaseRDelay1 + kLenRDelay1);
      WRITE(kBaseRDelay1, t);
      damp_r += damping * (y - damp_r);
      x = damp_r * decay;
      d = READ(kBaseRAp + kLenRAp); v = x - kDecayDiffusion2 * d;
      WRITE(kBaseRAp, v);
      WRITE(kBaseRDelay2, d + kDecayDiffusion2 * v);
    }

    // Output taps (Dattorro, table 2, scaled with the tank).
    float yl = READ(kBaseRDelay1 + 192) + READ(kBaseRDelay1 + 2141) -
        READ(kBaseRAp + 1377) + READ(kBaseRDelay2 + 1437) -
        READ(kBaseLDelay1 + 1433) - READ(kBaseLAp + 135) -
        READ(kBaseLDelay2 + 768);
    float yr = READ(kBaseLDelay1 + 254) + READ(kBaseLDelay1 + 2611) -
        READ(kBaseLAp + 884) + READ(kBaseLDelay2 + 1925) -
        READ(kBaseRDelay1 + 1520) - READ(kBaseRAp + 241) -
        READ(kBaseRDelay2 + 87);
    output_gain += output_gain_step;
    out[n].l = yl * output_gain;
    out[n].r = yr * output_gain;

    pos = (pos - 1) & kPlateMask;
  }
  #undef READ
  #undef WRITE
  pos_ = pos;
  predelay_write_ = predelay_write;
  low_cut_state_[0] = lc_s1;
  low_cut_state_[1] = lc_s2;
  bandwidth_state_ = bw_state;
  damping_state_[0] = damp_l;
  damping_state_[1] = damp_r;
}

}  // namespace poly4
