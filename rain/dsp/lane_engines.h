// Rain — Overcast's four held engines, rendering kLaneVoices voices per lane
// (MIT License).
//
// Generated from poly4/dsp/engines.h by rain/tools/fork_engines.py: the same
// DSP, with the voice count of a lane instead of Overcast's four chord
// voices. Do not edit: change the generator and run it again.

#ifndef RAIN_DSP_LANE_ENGINES_H_
#define RAIN_DSP_LANE_ENGINES_H_

#include "stmlib/stmlib.h"
#include "stmlib/dsp/filter.h"
#include "stmlib/dsp/polyblep.h"
#include "stmlib/utils/random.h"

#include "poly4/dsp/dsp_util.h"
#include "poly4/dsp/modulation_fx.h"
#include "poly4/params.h"
#include "rain/rain_params.h"

namespace rain {
namespace lane {

using namespace poly4;

// Block-rate inputs of a lane's engine.
struct LaneRender {
  float frequency[kLaneVoices];  // Hz
  float pan_l[kLaneVoices];
  float pan_r[kLaneVoices];
  // Per-voice gain (the note envelopes), ramped linearly across the block.
  float gain[kLaneVoices];
  float gain_increment[kLaneVoices];
  float timbre;                  // 0..1
  float character;               // 0..1
  float envelope;                // 0..1, the latest note's envelope
  // Struck engine (DX7).
  float note[kLaneVoices];       // MIDI pitch
  bool strike[kLaneVoices];      // note-on this block
  bool gate[kLaneVoices];        // key held
  float velocity[kLaneVoices];   // DX7 velocity
  const uint8_t* bank;           // DX7: the lane's 32-voice bank
  int wave;                      // Strings: StringsWave
};

// Band-limited sawtooth (PolyBLEP), -1..1.
struct BlepSaw {
  float phase;
  float next;
  void Init(float p) { phase = p; next = 0.0f; }
  inline float Next(float f) {
    float this_sample = next;
    float next_sample = 0.0f;
    phase += f;
    if (phase >= 1.0f) {
      phase -= 1.0f;
      float t = phase / f;
      this_sample -= stmlib::ThisBlepSample(t);
      next_sample -= stmlib::NextBlepSample(t);
    }
    next_sample += phase;
    next = next_sample;
    return 2.0f * this_sample - 1.0f;
  }
};

// Band-limited pulse with variable width (PolyBLEP on both edges), -1..1.
// From the square of Plaits' Oscillator (Emilie Gillet, MIT).
struct BlepPulse {
  float phase;
  float next;
  bool high;
  void Init(float p) { phase = p; next = 0.0f; high = p >= 0.5f; }
  inline float Next(float f, float pw) {
    float this_sample = next;
    float next_sample = 0.0f;
    phase += f;
    if (high ^ (phase >= pw)) {
      float t = (phase - pw) / f;
      this_sample += stmlib::ThisBlepSample(t);
      next_sample += stmlib::NextBlepSample(t);
      high = phase >= pw;
    }
    if (phase >= 1.0f) {
      phase -= 1.0f;
      float t = phase / f;
      this_sample -= stmlib::ThisBlepSample(t);
      next_sample -= stmlib::NextBlepSample(t);
      high = false;
    }
    next_sample += phase < pw ? 0.0f : 1.0f;
    next = next_sample;
    return 2.0f * this_sample - 1.0f;
  }
};

// ---------------------------------------------------------------------------
// 1. Ensemble Strings: 3 detuned saws + body sine per voice, string-machine
//    ensemble. TIMBRE = detune + brightness, CHARACTER = ensemble depth.
class StringsEngine {
 public:
  void Init(float* ensemble_buffer) {
    for (int v = 0; v < kLaneVoices; ++v) {
      for (int o = 0; o < 3; ++o) {
        saw_[v][o].Init(stmlib::Random::GetFloat());
      }
      sine_phase_[v] = stmlib::Random::GetWord();
      // Fixed phases: drawing them from Random would shift every later
      // random value (drift, other engines) away from v0.9's.
      pulse_[v].Init(0.13f + 0.21f * static_cast<float>(v));
      pwm_phase_[v] = 0.25f * static_cast<float>(v);
    }
    ensemble_.Init(ensemble_buffer);
  }

  void Render(const LaneRender& r, StereoFrame* out, float* mono, size_t size) {
    if (r.wave == STRINGS_WAVE_PULSE || r.wave == STRINGS_WAVE_SAW_PULSE) {
      RenderPulse(r, out, mono, size);
      return;
    }
    float t = r.timbre;
    float detune = 0.0015f + 0.0125f * t * t;
    float sine_amount = 0.45f * (1.0f - t);
    float saw_amount = 0.23f + 0.1f * t;
    float f[kLaneVoices][3];
    uint32_t sine_increment[kLaneVoices];
    for (int v = 0; v < kLaneVoices; ++v) {
      float base = r.frequency[v] / kSampleRate;
      CONSTRAIN(base, 0.0f, 0.4f);
      f[v][0] = base * (1.0f - detune);
      f[v][1] = base;
      f[v][2] = base * (1.0f + 0.97f * detune);
      sine_increment[v] = HzToPhaseIncrement(r.frequency[v]);
    }
    float g[kLaneVoices];
    for (int v = 0; v < kLaneVoices; ++v) g[v] = r.gain[v];
    for (size_t n = 0; n < size; ++n) {
      float l = 0.0f, rr = 0.0f, m = 0.0f;
      for (int v = 0; v < kLaneVoices; ++v) {
        float s = saw_[v][0].Next(f[v][0]) + saw_[v][1].Next(f[v][1]) +
            saw_[v][2].Next(f[v][2]);
        s *= saw_amount;
        sine_phase_[v] += sine_increment[v];
        s += sine_amount * Sine(sine_phase_[v]);
        s *= g[v];
        g[v] += r.gain_increment[v];
        l += s * r.pan_l[v];
        rr += s * r.pan_r[v];
        m += s;
      }
      float dry = 1.0f - 0.35f * r.character;
      out[n].l = l * dry;
      out[n].r = rr * dry;
      mono[n] = m * 0.5f;
    }
    post_amount_ = r.character;
  }

  // v1.0 waveforms (setup page, per slot), Juno style: a pulse with slow
  // PWM per voice. Pulse alone: TIMBRE = PWM depth (a steady square at 0, a
  // deep sweep at 1), with a little body sine at low TIMBRE. Saw + pulse:
  // the saw ensemble as above (TIMBRE = detune + brightness) over a pulse
  // with moderate PWM. CHARACTER stays the ensemble depth.
  void RenderPulse(const LaneRender& r, StereoFrame* out, float* mono,
                   size_t size) {
    const bool with_saw = r.wave == STRINGS_WAVE_SAW_PULSE;
    const float t = r.timbre;
    const float detune = 0.0015f + 0.0125f * t * t;
    // Levels matched to the saw ensemble (engine_test --strings-waves).
    const float saw_amount = with_saw ? 0.84f * (0.23f + 0.1f * t) : 0.0f;
    const float sine_amount = with_saw ? 0.336f * (1.0f - t) : 0.22f * (1.0f - t);
    const float pulse_amount = with_saw ? 0.224f : 0.32f;
    const float depth = with_saw ? 0.22f : 0.05f + 0.38f * t;
    float f[kLaneVoices][3];
    float pw[kLaneVoices];
    uint32_t sine_increment[kLaneVoices];
    for (int v = 0; v < kLaneVoices; ++v) {
      float base = r.frequency[v] / kSampleRate;
      CONSTRAIN(base, 0.0f, 0.4f);
      f[v][0] = base * (1.0f - detune);
      f[v][1] = base;
      f[v][2] = base * (1.0f + 0.97f * detune);
      sine_increment[v] = HzToPhaseIncrement(r.frequency[v]);
      pwm_phase_[v] += (0.55f + 0.07f * static_cast<float>(v)) *
          static_cast<float>(size) / kSampleRate;
      if (pwm_phase_[v] >= 1.0f) pwm_phase_[v] -= 1.0f;
      float w = 0.5f + depth * SineF(pwm_phase_[v]);
      float limit = 2.0f * base + 0.02f;
      CONSTRAIN(w, limit, 1.0f - limit);
      pw[v] = w;
    }
    float g[kLaneVoices];
    for (int v = 0; v < kLaneVoices; ++v) g[v] = r.gain[v];
    for (size_t n = 0; n < size; ++n) {
      float l = 0.0f, rr = 0.0f, m = 0.0f;
      for (int v = 0; v < kLaneVoices; ++v) {
        float s = pulse_amount * pulse_[v].Next(f[v][1], pw[v]);
        if (with_saw) {
          s += saw_amount * (saw_[v][0].Next(f[v][0]) + saw_[v][1].Next(f[v][1]) +
                             saw_[v][2].Next(f[v][2]));
        }
        sine_phase_[v] += sine_increment[v];
        s += sine_amount * Sine(sine_phase_[v]);
        s *= g[v];
        g[v] += r.gain_increment[v];
        l += s * r.pan_l[v];
        rr += s * r.pan_r[v];
        m += s;
      }
      float dry = 1.0f - 0.35f * r.character;
      out[n].l = l * dry;
      out[n].r = rr * dry;
      mono[n] = m * 0.5f;
    }
    post_amount_ = r.character;
  }

  // Rain: the ensemble runs after the lane's filter.
  void PostProcess(const float* mono, StereoFrame* out, size_t size) {
    ensemble_.Process(mono, out, post_amount_, size);
  }

 private:
  float post_amount_;
  BlepSaw saw_[kLaneVoices][3];
  BlepPulse pulse_[kLaneVoices];
  float pwm_phase_[kLaneVoices];
  uint32_t sine_phase_[kLaneVoices];
  Ensemble ensemble_;
};

// ---------------------------------------------------------------------------
// 2. Tonewheel Organ (clean): 9 drawbars per voice, no key click, no
//    percussion. TIMBRE morphs through 8 registrations, CHARACTER selects the
//    rotary speaker (off / slow / fast).
const int kNumDrawbars = 9;
const int kNumRegistrations = 8;

class OrganEngine {
 public:
  void Init(float* rotary_buffer) {
    for (int v = 0; v < kLaneVoices; ++v) {
      base_phase_[v] = 0;
      for (int d = 0; d < kNumDrawbars; ++d) {
        // Fixed random phase per tonewheel: no phase-aligned peaks.
        offset_[v][d] = stmlib::Random::GetWord();
      }
    }
    rotary_.Init(rotary_buffer);
  }

  void Render(const LaneRender& r, StereoFrame* out, float* mono, size_t size) {
    // Drawbar footages as multiples of f / 4:
    //   16' 5 1/3' 8' 4' 2 2/3' 2' 1 3/5' 1 1/3' 1'
    static const uint32_t kMultiple[kNumDrawbars] = {
      2, 6, 4, 8, 12, 16, 20, 24, 32 };
    static const uint8_t kRegistration[kNumRegistrations][kNumDrawbars] = {
      { 0, 0, 8, 0, 0, 0, 0, 0, 0 },  // Flute 8'
      { 0, 0, 8, 4, 0, 0, 0, 0, 0 },  // Soft 8' + 4'
      { 8, 0, 8, 0, 0, 0, 0, 0, 0 },  // Warm 16' + 8'
      { 8, 8, 8, 0, 0, 0, 0, 0, 0 },  // Classic 88 8000 000
      { 6, 8, 8, 6, 0, 0, 0, 0, 0 },  // Ballad 68 8600 000
      { 8, 8, 8, 8, 0, 0, 0, 0, 0 },  // Gospel 88 8800 000
      { 8, 8, 8, 8, 0, 0, 0, 0, 8 },  // Bright 88 8800 008
      { 8, 8, 8, 8, 8, 8, 8, 8, 8 },  // Full organ
    };
    // -3 dB per drawbar step.
    static const float kLevel[9] = {
      0.0f, 0.0891f, 0.1259f, 0.1778f, 0.2512f, 0.3548f, 0.5012f, 0.7079f,
      1.0f };

    float position = r.timbre * static_cast<float>(kNumRegistrations - 1);
    int32_t index = static_cast<int32_t>(position);
    if (index > kNumRegistrations - 2) index = kNumRegistrations - 2;
    float fraction = position - static_cast<float>(index);
    float amplitude[kNumDrawbars];
    float energy = 0.0f;
    for (int d = 0; d < kNumDrawbars; ++d) {
      float a = kLevel[kRegistration[index][d]];
      float b = kLevel[kRegistration[index + 1][d]];
      amplitude[d] = a + (b - a) * fraction;
      energy += amplitude[d] * amplitude[d];
    }
    float normalization = 0.42f / sqrtf(energy);

    // Active partials per voice (skip silent drawbars, fold back the top).
    int count[kLaneVoices];
    uint32_t base_increment[kLaneVoices];
    uint32_t multiple[kLaneVoices][kNumDrawbars];
    uint32_t offset[kLaneVoices][kNumDrawbars];
    float gain[kLaneVoices][kNumDrawbars];
    for (int v = 0; v < kLaneVoices; ++v) {
      base_increment[v] = HzToPhaseIncrement(r.frequency[v] * 0.25f);
      count[v] = 0;
      for (int d = 0; d < kNumDrawbars; ++d) {
        if (amplitude[d] < 0.001f) continue;
        uint32_t k = kMultiple[d];
        // Tonewheel foldback: the top of the range repeats an octave down.
        while (r.frequency[v] * 0.25f * static_cast<float>(k) > 5900.0f &&
               (k & 1) == 0) {
          k >>= 1;
        }
        int c = count[v]++;
        multiple[v][c] = k;
        offset[v][c] = offset_[v][d];
        gain[v][c] = amplitude[d] * normalization;
      }
    }
    // Partial-major loop: each partial's phase, increment and gain stay in
    // registers for the whole block (about 2x faster than voice-major).
    for (size_t n = 0; n < size; ++n) {
      out[n].l = out[n].r = 0.0f;
      mono[n] = 0.0f;
    }
    for (int v = 0; v < kLaneVoices; ++v) {
      float voice[kBlockSize];
      for (size_t n = 0; n < size; ++n) voice[n] = 0.0f;
      uint32_t base = base_phase_[v];
      int c = 0;
      // Two partials per pass: half the loads/stores of the voice buffer.
      for (; c + 1 < count[v]; c += 2) {
        uint32_t k1 = multiple[v][c];
        uint32_t k2 = multiple[v][c + 1];
        uint32_t phase1 = base * k1 + offset[v][c];
        uint32_t phase2 = base * k2 + offset[v][c + 1];
        uint32_t increment1 = base_increment[v] * k1;
        uint32_t increment2 = base_increment[v] * k2;
        float g1 = gain[v][c];
        float g2 = gain[v][c + 1];
        for (size_t n = 0; n < size; ++n) {
          phase1 += increment1;
          phase2 += increment2;
          voice[n] += g1 * Sine(phase1) + g2 * Sine(phase2);
        }
      }
      if (c < count[v]) {
        uint32_t k = multiple[v][c];
        uint32_t phase = base * k + offset[v][c];
        uint32_t increment = base_increment[v] * k;
        float g = gain[v][c];
        for (size_t n = 0; n < size; ++n) {
          phase += increment;
          voice[n] += g * Sine(phase);
        }
      }
      base_phase_[v] = base + base_increment[v] * static_cast<uint32_t>(size);
      float pan_l = r.pan_l[v];
      float pan_r = r.pan_r[v];
      float g = r.gain[v];
      float g_increment = r.gain_increment[v];
      for (size_t n = 0; n < size; ++n) {
        float s = voice[n] * g;
        g += g_increment;
        out[n].l += s * pan_l;
        out[n].r += s * pan_r;
        mono[n] += s * 0.7f;
      }
    }
    post_amount_ = r.character;
  }

  // Rain: the rotary speaker runs after the lane's filter.
  void PostProcess(const float* mono, StereoFrame* out, size_t size) {
    rotary_.Process(mono, out, out, post_amount_, size);
  }

 private:
  float post_amount_;
  uint32_t base_phase_[kLaneVoices];
  uint32_t offset_[kLaneVoices][kNumDrawbars];
  Rotary rotary_;
};

// ---------------------------------------------------------------------------
// 3. Vox Choir: 2 detuned saws per voice with vibrato through a vowel
//    formant bank. TIMBRE sweeps oo -> oh -> ah -> eh -> ee, CHARACTER moves
//    the formants from a deep chest choir to a light head-voice choir.
const int kNumVowels = 5;
const int kNumFormants = 3;

class ChoirEngine {
 public:
  void Init(float* ensemble_buffer) {
    for (int v = 0; v < kLaneVoices; ++v) {
      saw_[v][0].Init(stmlib::Random::GetFloat());
      saw_[v][1].Init(stmlib::Random::GetFloat());
      vibrato_phase_[v] = stmlib::Random::GetFloat();
      vibrato_rate_[v] = (4.6f + 0.35f * static_cast<float>(v)) / 1000.0f;
    }
    for (int c = 0; c < 2; ++c) {
      tilt_[c] = 0.0f;
      for (int i = 0; i < kNumFormants; ++i) {
        formant_[c][i].Init();
      }
    }
    ensemble_.Init(ensemble_buffer);
  }

  void Render(const LaneRender& r, StereoFrame* out, float* mono, size_t size) {
    // Formant frequency, bandwidth (Hz) and gain for each vowel.
    static const float kFormant[kNumVowels][kNumFormants][3] = {
      { { 325.0f, 70.0f, 1.0f }, { 700.0f, 90.0f, 0.35f }, { 2530.0f, 140.0f, 0.10f } },  // oo
      { { 450.0f, 70.0f, 1.0f }, { 800.0f, 90.0f, 0.55f }, { 2830.0f, 140.0f, 0.12f } },  // oh
      { { 800.0f, 80.0f, 1.0f }, { 1150.0f, 90.0f, 0.60f }, { 2800.0f, 140.0f, 0.18f } }, // ah
      { { 400.0f, 70.0f, 1.0f }, { 1600.0f, 90.0f, 0.45f }, { 2700.0f, 140.0f, 0.20f } }, // eh
      { { 350.0f, 60.0f, 1.0f }, { 2000.0f, 100.0f, 0.40f }, { 2800.0f, 140.0f, 0.22f } },// ee
    };
    float position = r.timbre * static_cast<float>(kNumVowels - 1);
    int32_t index = static_cast<int32_t>(position);
    if (index > kNumVowels - 2) index = kNumVowels - 2;
    float fraction = position - static_cast<float>(index);
    static const float kVowelGain[kNumVowels] = {
      0.891f, 1.396f, 2.399f, 1.230f, 1.023f };
    float vowel_gain = kVowelGain[index] +
        (kVowelGain[index + 1] - kVowelGain[index]) * fraction;
    // CHARACTER: formant scale, from a deep chest choir (x 0.84) to a light
    // head-voice choir (x 1.2), plus a little breath.
    float formant_scale = 0.84f + 0.36f * r.character;
    float formant_gain[kNumFormants];
    for (int i = 0; i < kNumFormants; ++i) {
      const float* a = kFormant[index][i];
      const float* b = kFormant[index + 1][i];
      float f = (a[0] + (b[0] - a[0]) * fraction) * formant_scale;
      float bw = a[1] + (b[1] - a[1]) * fraction;
      formant_gain[i] = a[2] + (b[2] - a[2]) * fraction;
      for (int c = 0; c < 2; ++c) {
        formant_[c][i].set_f_q<stmlib::FREQUENCY_FAST>(f / kSampleRate, f / bw);
      }
    }

    float f[kLaneVoices][2];
    for (int v = 0; v < kLaneVoices; ++v) {
      vibrato_phase_[v] += vibrato_rate_[v] * static_cast<float>(size) * 0.03125f;
      if (vibrato_phase_[v] >= 1.0f) vibrato_phase_[v] -= 1.0f;
      float vibrato = 1.0f + 0.0028f * SineF(vibrato_phase_[v]);
      float base = r.frequency[v] / kSampleRate * vibrato;
      CONSTRAIN(base, 0.0f, 0.4f);
      f[v][0] = base * 0.9962f;  // -6.6 cents
      f[v][1] = base * 1.0041f;  // +7.1 cents
    }
    float breath = 0.015f + 0.035f * r.character;
    const float kTilt = 0.21f;  // ~1.2 kHz one-pole
    float g[kLaneVoices];
    for (int v = 0; v < kLaneVoices; ++v) g[v] = r.gain[v];
    for (size_t n = 0; n < size; ++n) {
      float l = 0.0f, rr = 0.0f;
      for (int v = 0; v < kLaneVoices; ++v) {
        float s = 0.5f * g[v] * (saw_[v][0].Next(f[v][0]) + saw_[v][1].Next(f[v][1]));
        g[v] += r.gain_increment[v];
        l += s * r.pan_l[v];
        rr += s * r.pan_r[v];
      }
      float noise_l = static_cast<float>(stmlib::Random::GetSample()) * (1.0f / 32768.0f);
      float noise_r = static_cast<float>(stmlib::Random::GetSample()) * (1.0f / 32768.0f);
      tilt_[0] += kTilt * (l - tilt_[0]);
      tilt_[1] += kTilt * (rr - tilt_[1]);
      float x[2] = { tilt_[0] + breath * noise_l, tilt_[1] + breath * noise_r };
      float y[2];
      for (int c = 0; c < 1; ++c) {
        float s = 0.12f * x[c];
        for (int i = 0; i < kNumFormants; ++i) {
          s += formant_gain[i] *
              formant_[c][i].Process<stmlib::FILTER_MODE_BAND_PASS_NORMALIZED>(x[c]);
        }
        y[c] = s;
      }
      y[1] = y[0];
      y[0] *= vowel_gain;
      y[1] *= vowel_gain;
      out[n].l = y[0] * 1.6f;
      out[n].r = y[1] * 1.6f;
      mono[n] = 0.8f * (y[0] + y[1]);
    }
    post_amount_ = 0.55f;
  }

  // Rain: the ensemble runs after the lane's filter.
  void PostProcess(const float* mono, StereoFrame* out, size_t size) {
    ensemble_.Process(mono, out, post_amount_, size);
  }

 private:
  float post_amount_;
  BlepSaw saw_[kLaneVoices][2];
  float vibrato_phase_[kLaneVoices];
  float vibrato_rate_[kLaneVoices];
  float tilt_[2];
  stmlib::Svf formant_[2][kNumFormants];
  Ensemble ensemble_;
};

// ---------------------------------------------------------------------------
// 4. FM Glass Pad: two 2-operator stacks per voice crossfaded along a path of
//    musical ratios, modulation index swelling with the envelope. TIMBRE walks
//    the ratio path (warm 1:1 -> hollow 1:2 -> reed 1:3 -> bright 1:4 ->
//    glass 1:7), CHARACTER = brightness (index), then feedback grit.
const int kNumFmSets = 5;

class FmEngine {
 public:
  void Init(float* ensemble_buffer) {
    for (int v = 0; v < kLaneVoices; ++v) {
      for (int k = 0; k < 2; ++k) {
        carrier_phase_[v][k] = stmlib::Random::GetWord();
        modulator_phase_[v][k] = stmlib::Random::GetWord();
        previous_modulator_[v][k] = 0.0f;
      }
      lfo_phase_[v] = stmlib::Random::GetFloat();
    }
    ensemble_.Init(ensemble_buffer);
  }

  void Render(const LaneRender& r, StereoFrame* out, float* mono, size_t size) {
    static const float kModulatorRatio[kNumFmSets] = { 1.0f, 2.0f, 3.0f, 4.0f, 7.01f };
    static const float kIndex[kNumFmSets] = { 1.6f, 1.4f, 1.1f, 0.8f, 0.6f };  // radians
    static const float kSetGain[kNumFmSets] = { 0.617f, 1.109f, 0.832f, 0.832f, 0.832f };
    float position = r.timbre * static_cast<float>(kNumFmSets - 1);
    int32_t set = static_cast<int32_t>(position);
    if (set > kNumFmSets - 2) set = kNumFmSets - 2;
    float fraction = position - static_cast<float>(set);
    float weight[2] = {
      (1.0f - fraction) * kSetGain[set], fraction * kSetGain[set + 1] };
    int sets[2] = { set, set + 1 };
    bool use_second = fraction > 0.001f;
    bool use_first = fraction < 0.999f;

    const float kTwoPiInverse = 0.159154943f;
    // CHARACTER: brightness (modulation index x 0.55 .. x 1.6) and, in the
    // upper half, modulator feedback for a touch of grit.
    float index_scale = 0.55f + 1.05f * r.character;
    float feedback = r.character > 0.5f ? 0.2f * (r.character - 0.5f) : 0.0f;
    float swell = 0.4f + 0.6f * r.envelope;
    uint32_t carrier_increment[kLaneVoices];
    uint32_t modulator_increment[kLaneVoices][2];
    float index[kLaneVoices][2];
    for (int v = 0; v < kLaneVoices; ++v) {
      lfo_phase_[v] += (0.11f + 0.03f * static_cast<float>(v)) *
          static_cast<float>(size) / kSampleRate;
      if (lfo_phase_[v] >= 1.0f) lfo_phase_[v] -= 1.0f;
      float lfo = 1.0f + 0.12f * SineF(lfo_phase_[v]);
      carrier_increment[v] = HzToPhaseIncrement(r.frequency[v]);
      for (int k = 0; k < 2; ++k) {
        modulator_increment[v][k] = HzToPhaseIncrement(
            r.frequency[v] * kModulatorRatio[sets[k]]);
        float i = kIndex[sets[k]] * kTwoPiInverse * swell * lfo * index_scale;
        CONSTRAIN(i, 0.0f, 0.55f);
        index[v][k] = i;
      }
    }
    float g[kLaneVoices];
    for (int v = 0; v < kLaneVoices; ++v) g[v] = r.gain[v];
    for (size_t n = 0; n < size; ++n) {
      float l = 0.0f, rr = 0.0f, m = 0.0f;
      for (int v = 0; v < kLaneVoices; ++v) {
        float s = 0.0f;
        for (int k = 0; k < 2; ++k) {
          if ((k == 0 && !use_first) || (k == 1 && !use_second)) continue;
          modulator_phase_[v][k] += modulator_increment[v][k];
          int32_t fb = static_cast<int32_t>(
              feedback * previous_modulator_[v][k] * 4294967296.0f);
          float mod = Sine(modulator_phase_[v][k] + static_cast<uint32_t>(fb));
          previous_modulator_[v][k] = mod;
          carrier_phase_[v][k] += carrier_increment[v];
          int32_t pm = static_cast<int32_t>(index[v][k] * mod * 4294967296.0f);
          s += weight[k] * Sine(carrier_phase_[v][k] + static_cast<uint32_t>(pm));
        }
        s *= 0.5f * g[v];
        g[v] += r.gain_increment[v];
        l += s * r.pan_l[v];
        rr += s * r.pan_r[v];
        m += s;
      }
      out[n].l = l;
      out[n].r = rr;
      mono[n] = m * 0.5f;
    }
    post_amount_ = 0.3f;
  }

  // Rain: the ensemble runs after the lane's filter.
  void PostProcess(const float* mono, StereoFrame* out, size_t size) {
    ensemble_.Process(mono, out, post_amount_, size);
  }

 private:
  float post_amount_;
  uint32_t carrier_phase_[kLaneVoices][2];
  uint32_t modulator_phase_[kLaneVoices][2];
  float previous_modulator_[kLaneVoices][2];
  float lfo_phase_[kLaneVoices];
  Ensemble ensemble_;
};

}  // namespace lane
}  // namespace rain

#endif  // RAIN_DSP_LANE_ENGINES_H_
