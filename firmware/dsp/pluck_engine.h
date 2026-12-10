// Overcast — Pluck engine: four plucked strings and mallets (MIT License).
//
// A struck engine (like the DX7): each voice sounds when the synth strikes
// it (a trigger, a note change, strummed or not) and then rings out on its
// own. Strings are Karplus-Strong loops (half-float delay lines: 16 bits
// that keep their precision as the string dies away, one-pole loop filter,
// linear-interpolated fractional delay) excited by a filtered noise
// burst shaped by the pluck position. The mallet is a three-mode resonator
// bank tuned like a marimba bar.
//
// TIMBRE: nylon (dark, soft) -> steel (bright, twangy) -> harp (plucked in the
// middle: hollow, long) -> mallet (crossfade over the last fifth).
// CHARACTER: decay, short to long (0.2 s to 12 s for strings, 0.15 s to 3 s
// for the mallet).

#ifndef POLY4_DSP_PLUCK_ENGINE_H_
#define POLY4_DSP_PLUCK_ENGINE_H_

#include <algorithm>

#include "stmlib/stmlib.h"
#include "stmlib/utils/random.h"

#include "poly4/dsp/dsp_util.h"
#include "poly4/dsp/engines.h"
#include "poly4/dsp/plate_reverb.h"  // Half

namespace poly4 {

const int kPluckLineSize = 1024;        // 32 ms: lowest string 31.25 Hz
const float kPluckMaxPeriod = 1000.0f;  // lower notes are folded up an octave
const int kNumMalletModes = 3;
const float kMalletRatio[kNumMalletModes] = { 1.0f, 3.99f, 9.24f };
const float kMalletAmplitude[kNumMalletModes] = { 1.0f, 0.42f, 0.16f };
const float kStringToMallet = 0.8f;     // TIMBRE where the mallet fades in
const float kStringLevel = 5.0f;        // output gains (then the engine trim)
const float kMalletLevel = 0.9f;
const float kExcitationLevel = 0.385f;  // 0.55 x 0.7, as when filled at once
const float kExcitationMute = 0.15f;    // what is left of the ringing string

// 1 / sqrt(x) for x around 0.5 .. 1 (block rate): two Newton steps.
inline float FastRsqrt(float x) {
  union { float f; uint32_t i; } u;
  u.f = x;
  u.i = 0x5f3759df - (u.i >> 1);
  float y = u.f;
  y = y * (1.5f - 0.5f * x * y * y);
  y = y * (1.5f - 0.5f * x * y * y);
  return y;
}

class PluckEngine {
 public:
  // lines: four kPluckLineSize buffers (they may live in different RAMs).
  void Init(Half* const lines[kNumVoices]) {
    for (int v = 0; v < kNumVoices; ++v) {
      line_[v] = lines[v];
      std::fill(&line_[v][0], &line_[v][kPluckLineSize], FloatToHalf(0.0f));
      write_[v] = 0;
      lp_[v] = 0.0f;
      dc_x1_[v] = dc_y1_[v] = 0.0f;
      excitation_[v].remaining = 0;
      excitation_[v].seed = excitation_[v].seed_lagged = 1;
      for (int k = 0; k < kNumMalletModes; ++k) {
        mode_y1_[v][k] = mode_y2_[v][k] = 0.0f;
      }
    }
  }

  void Render(const VoiceRender& r, StereoFrame* out, float* mono, size_t size) {
    // Material.
    float t = r.timbre;
    CONSTRAIN(t, 0.0f, 1.0f);
    float mallet = t > kStringToMallet ? (t - kStringToMallet) / (1.0f - kStringToMallet) : 0.0f;
    float string_level = 1.0f - mallet;
    float u = std::min(t / kStringToMallet, 1.0f);
    // Nylon (u = 0), steel (u = 0.5), harp (u = 1). The loop filter's
    // cutoff is set in harmonics of each note, so high and low strings keep
    // the same tone.
    float exciter, harmonics, position;
    if (u < 0.5f) {
      float x = u * 2.0f;
      exciter = 0.12f + (0.85f - 0.12f) * x;
      harmonics = 5.0f + (28.0f - 5.0f) * x;
      position = 0.19f + (0.09f - 0.19f) * x;
    } else {
      float x = (u - 0.5f) * 2.0f;
      exciter = 0.85f + (0.55f - 0.85f) * x;
      harmonics = 28.0f + (14.0f - 28.0f) * x;
      position = 0.09f + (0.47f - 0.09f) * x;
    }
    float c = r.character;
    CONSTRAIN(c, 0.0f, 1.0f);
    float string_t60 = 0.2f * FastExp2(c * 5.907f);   // 0.2 s .. 12 s
    float mallet_t60 = 0.15f * FastExp2(c * 4.322f);  // 0.15 s .. 3 s

    for (size_t n = 0; n < size; ++n) {
      out[n].l = out[n].r = 0.0f;
      mono[n] = 0.0f;
    }
    for (int v = 0; v < kNumVoices; ++v) {
      float f = MidiToHz(r.note[v]);
      float period = kSampleRate / f;
      while (period > kPluckMaxPeriod) {
        period *= 0.5f;
      }
      if (period < 4.0f) period = 4.0f;

      // Mallet resonators: y[n] = a1 y[n-1] - a2 y[n-2].
      float a1[kNumMalletModes], a2[kNumMalletModes], sin_w[kNumMalletModes];
      for (int k = 0; k < kNumMalletModes; ++k) {
        float w = f * kMalletRatio[k] / kSampleRate;
        if (w > 0.45f) w = 0.45f;
        float t60 = mallet_t60 / (1.0f + 1.6f * static_cast<float>(k));
        float radius = FastExp2(-9.966f / (t60 * kSampleRate));
        a1[k] = 2.0f * radius * SineF(w + 0.25f);  // 2 r cos(w)
        a2[k] = radius * radius;
        sin_w[k] = SineF(w);
      }
      if (r.strike[v]) {
        if (string_level > 0.0f) StartExcitation(v, period, exciter, position);
        if (mallet > 0.0f) {
          for (int k = 0; k < kNumMalletModes; ++k) {
            // An impulse of A sin(w) on y[n-1] rings at amplitude A.
            mode_y1_[v][k] += kMalletAmplitude[k] * kMalletLevel * sin_w[k];
          }
        }
      }
      // One-pole loop filter y += b (x - y), cutoff = harmonics x f:
      // b = 1 - e^(-2 pi fc / fs) = 1 - 2^(-9.0647 fc / fs).
      float damping = 1.0f - FastExp2(-9.0647f * harmonics * f / kSampleRate);
      CONSTRAIN(damping, 0.05f, 0.999f);
      // Loop delay: the period minus the loop filter's phase delay at the
      // fundamental, plus the lead of the DC blocker (a one-pole high-pass at
      // f / 64: atan(1 / 64) = 0.0156 rad). The low-pass phase,
      // atan2((1 - b) sin w, 1 - (1 - b) cos w), stays under 0.2 rad.
      const float omega = 6.2831853f / period;
      float a_lp = 1.0f - damping;
      float sin_w0 = SineF(1.0f / period);
      float cos_w0 = SineF(1.0f / period + 0.25f);
      float ratio = a_lp * sin_w0 / (1.0f - a_lp * cos_w0);
      float r2 = ratio * ratio;
      float lp_phase = ratio * (1.0f - r2 * (1.0f / 3.0f) + r2 * r2 * 0.2f);
      float delay = period - (lp_phase - 0.0156f) / omega;
      if (delay < 2.0f) delay = 2.0f;
      float dc_r = 1.0f - omega * (1.0f / 64.0f);
      float dc_norm = 0.5f * (1.0f + dc_r);
      // Loop gain: the fundamental at -60 dB after string_t60 seconds
      // (string_t60 * f periods), the loop filter's loss at the fundamental
      // made up: |H|^2 = b^2 / (1 - 2 (1 - b) cos w + (1 - b)^2).
      float loop_gain = FastExp2(-9.966f * period / (string_t60 * kSampleRate));
      float h2 = damping * damping / (1.0f - 2.0f * a_lp * cos_w0 + a_lp * a_lp);
      // The make-up for the low-pass can take the gain itself over 1: the
      // loop only sustains its resonances, the harmonics (each at or below
      // the fundamental through the low-pass, the normalized DC blocker
      // never above 1) and DC (blocked), so the fundamental's gain,
      // loop_gain |H(f)| = the target, bounds them all.
      // The linear interpolation is a low-pass too:
      // |H|^2 = (1 - d)^2 + d^2 + 2 d (1 - d) cos w.
      float d = delay - static_cast<float>(static_cast<int32_t>(delay));
      float interpolation2 = (1.0f - d) * (1.0f - d) + d * d +
          2.0f * d * (1.0f - d) * cos_w0;
      loop_gain *= FastRsqrt(h2 * interpolation2);
      int32_t delay_integral = static_cast<int32_t>(delay);
      float delay_fractional = delay - static_cast<float>(delay_integral);

      Half* line = line_[v];
      int32_t w_index = write_[v];
      float lp = lp_[v];
      float dc_x1 = dc_x1_[v];
      float dc_y1 = dc_y1_[v];
      Excitation excitation = excitation_[v];
      bool exciting = excitation.remaining > 0;
      float g = r.gain[v];
      const float g_increment = r.gain_increment[v];
      const float pan_l = r.pan_l[v];
      const float pan_r = r.pan_r[v];
      float y1[kNumMalletModes], y2[kNumMalletModes];
      for (int k = 0; k < kNumMalletModes; ++k) {
        y1[k] = mode_y1_[v][k];
        y2[k] = mode_y2_[v][k];
      }
      const int32_t mask = kPluckLineSize - 1;
      for (size_t n = 0; n < size; ++n) {
        float s = 0.0f;
        if (string_level > 0.0f) {
          int32_t read = w_index - delay_integral;
          float a = HalfToFloat(line[read & mask]);
          float b = HalfToFloat(line[(read - 1) & mask]);
          float x = a + (b - a) * delay_fractional;
          lp += damping * (x - lp);
          // Normalized DC blocker: unity gain at Nyquist, so the loop never
          // goes over 1 where the low-pass lets everything through.
          float hp = dc_norm * (lp - dc_x1) + dc_r * dc_y1;
          dc_x1 = lp;
          dc_y1 = hp;
          float y = hp * loop_gain;
          if (exciting) {
            // The finger comes down in about 1 ms, not in one sample.
            excitation.mute += (kExcitationMute - excitation.mute) * 0.06f;
            y = y * excitation.mute + NextExcitation(&excitation);
            exciting = excitation.remaining > 0;
          }
          line[w_index & mask] = FloatToHalf(y);
          s += y * string_level * kStringLevel;
        }
        w_index = (w_index + 1) & mask;
        if (mallet > 0.0f) {
          float m = 0.0f;
          for (int k = 0; k < kNumMalletModes; ++k) {
            float y = a1[k] * y1[k] - a2[k] * y2[k];
            y2[k] = y1[k];
            y1[k] = y;
            m += y;
          }
          s += m * mallet;
        }
        s *= g;
        g += g_increment;
        out[n].l += s * pan_l;
        out[n].r += s * pan_r;
        mono[n] += s;
      }
      write_[v] = w_index;
      lp_[v] = lp;
      dc_x1_[v] = dc_x1;
      dc_y1_[v] = dc_y1;
      excitation_[v] = excitation;
      for (int k = 0; k < kNumMalletModes; ++k) {
        // Flush denormals and long silences.
        mode_y1_[v][k] = fabsf(y1[k]) < 1e-9f ? 0.0f : y1[k];
        mode_y2_[v][k] = fabsf(y2[k]) < 1e-9f ? 0.0f : y2[k];
      }
    }
    for (size_t n = 0; n < size; ++n) {
      mono[n] *= 0.5f;
    }
  }

 private:
  // A pluck, streamed into the loop over its first period (cheap at strike
  // time, and heard at once: the output is what is written into the loop):
  // low-passed noise (the plectrum's brightness) minus the same noise one
  // pluck position later (the comb of the plucking point), made by a second
  // generator with the same seed that starts that much later. While it
  // plays, what was ringing is mostly damped (a finger on the string).
  void StartExcitation(int v, float period, float brightness, float position) {
    Excitation& e = excitation_[v];
    int32_t length = static_cast<int32_t>(period);
    if (length < 4) length = 4;
    e.remaining = length;
    e.lag = static_cast<int32_t>(position * static_cast<float>(length));
    if (e.lag < 1) e.lag = 1;
    e.count = 0;
    e.seed = e.seed_lagged = stmlib::Random::GetWord();
    e.lp = e.lp_lagged = 0.0f;
    e.brightness = brightness;
    e.mute = 1.0f;
  }

  struct Excitation {
    int32_t remaining;   // samples left (0 = idle)
    int32_t lag;         // pluck position, in samples
    int32_t count;
    uint32_t seed;
    uint32_t seed_lagged;
    float lp;
    float lp_lagged;
    float brightness;
    float mute;          // gain on what was ringing, down to kExcitationMute
  };

  // Next excitation sample, or 0 when idle.
  static inline float NextExcitation(Excitation* e) {
    if (e->remaining <= 0) return 0.0f;
    const float kToFloat = 1.0f / 2147483648.0f;
    e->seed = e->seed * 1664525u + 1013904223u;
    e->lp += e->brightness * (static_cast<float>(static_cast<int32_t>(e->seed)) * kToFloat - e->lp);
    float x = e->lp;
    if (e->count >= e->lag) {
      e->seed_lagged = e->seed_lagged * 1664525u + 1013904223u;
      e->lp_lagged += e->brightness *
          (static_cast<float>(static_cast<int32_t>(e->seed_lagged)) * kToFloat - e->lp_lagged);
      x -= e->lp_lagged;
    }
    ++e->count;
    --e->remaining;
    return x * kExcitationLevel;
  }


  Half* line_[kNumVoices];
  int32_t write_[kNumVoices];
  float lp_[kNumVoices];
  float dc_x1_[kNumVoices];
  float dc_y1_[kNumVoices];
  Excitation excitation_[kNumVoices];
  float mode_y1_[kNumVoices][kNumMalletModes];
  float mode_y2_[kNumVoices][kNumMalletModes];
};

}  // namespace poly4

#endif  // POLY4_DSP_PLUCK_ENGINE_H_
