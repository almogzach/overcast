// Poly-4 host test — measures the effects and the whole chain:
//   1. delay feedback knob -> number of repeats (down to -24 dB)
//   2. delay storage cleanliness (12-bit float codec, sine THD+N)
//   3. plate reverb RT60 against the decay knob, freeze stability
//   4. Juno filter: DC gain, response at the cutoff, open response
//   5. master: dead-zone transparency, limiter ceiling
//   6. whole chain at default and at heavy FX settings: peaks, RMS, limiter
// Exits with a non-zero status when a check fails.

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <vector>

#include "stmlib/utils/random.h"

#include "poly4/config.h"
#include "poly4/controls.h"
#include "poly4/dsp/processor.h"
#include "poly4/persistent.h"

using namespace poly4;

static uint8_t delay_buffer[38912 * 3];
static int16_t reverb_buffer[kPlateBufferSize];
static int16_t predelay_buffer[kPredelaySize];
static float ensemble_buffer[kEnsembleBufferSize];
static float rotary_buffer[kRotaryBufferSize];
static float chorus_buffer[2 * kChorusBufferSize];

static int failures = 0;
static void Check(bool ok, const char* what) {
  printf("  [%s] %s\n", ok ? "ok" : "FAIL", what);
  if (!ok) ++failures;
}

static float Db(float x) { return 20.0f * log10f(std::max(x, 1e-9f)); }

// --- 1. Feedback -> repeats -------------------------------------------------
static int CountRepeats(float knob) {
  static TapeDelay delay;
  delay.Init(delay_buffer, sizeof(delay_buffer));
  DelayParams p;
  memset(&p, 0, sizeof(p));
  p.time = 3200.0f;  // 100 ms
  p.feedback = knob;
  p.mix = 1.0f;
  p.tone = 0.5f;
  p.reverse = false;  // ping-pong: echoes alternate left and right
  const int kEchoes = 60;
  std::vector<float> out(static_cast<size_t>(3200 * (kEchoes + 1)));
  StereoFrame block[kBlockSize];
  size_t t = 0;
  for (size_t b = 0; b < out.size() / kBlockSize; ++b) {
    for (size_t n = 0; n < kBlockSize; ++n, ++t) {
      float x = t < 64 ? 0.5f * sinf(3.14159f * t / 64.0f) : 0.0f;  // smooth click
      block[n].l = block[n].r = x;
    }
    delay.Process(p, block, kBlockSize);
    for (size_t n = 0; n < kBlockSize; ++n) {
      out[b * kBlockSize + n] = block[n].l + block[n].r;
    }
  }
  float first = 0.0f;
  int repeats = 0;
  for (int e = 1; e <= kEchoes; ++e) {
    float peak = 0.0f;
    for (size_t i = e * 3200u - 400u; i < e * 3200u + 400u && i < out.size(); ++i) {
      peak = std::max(peak, fabsf(out[i]));
    }
    if (e == 1) {
      first = peak;
    } else if (Db(peak / first) > -24.0f) {
      repeats = e - 1;
    }
  }
  return repeats;
}

// --- 2. Delay codec cleanliness ---------------------------------------------
static float CodecSnrDb(float level) {
  // Round trip through the 12-bit float codec, 1 kHz sine.
  double signal = 0.0, noise = 0.0;
  for (int n = 0; n < 32000; ++n) {
    float x = level * sinf(6.2831853f * 1000.0f * n / 32000.0f);
    float y = TapeDelay::Decode(TapeDelay::Encode(x));
    signal += x * x;
    noise += (y - x) * (y - x);
  }
  return 10.0f * log10f(static_cast<float>(signal / noise));
}

// --- 3. Reverb RT60 ----------------------------------------------------------
static float MeasureRt60(float decay_knob, bool freeze_check, float* freeze_drift) {
  static PlateReverb reverb;
  reverb.Init(reverb_buffer, predelay_buffer);
  ReverbParams p;
  memset(&p, 0, sizeof(p));
  p.decay = decay_knob;
  p.predelay = 0.0f;
  p.tone = 0.5f;
  p.modulation = 0.4f;
  const size_t kSeconds = 30;
  std::vector<float> energy;  // per 10 ms window
  StereoFrame in[kBlockSize], out[kBlockSize];
  double window = 0.0;
  size_t t = 0;
  stmlib::Random::Seed(1);
  float freeze_start = 0.0f, freeze_end = 0.0f;
  for (size_t b = 0; b < kSeconds * 1000; ++b) {
    for (size_t n = 0; n < kBlockSize; ++n, ++t) {
      // 50 ms noise burst.
      float x = t < 1600 ? (stmlib::Random::GetFloat() - 0.5f) : 0.0f;
      in[n].l = in[n].r = x;
    }
    if (freeze_check) p.freeze = t > 4000;
    reverb.Process(p, in, out, kBlockSize);
    for (size_t n = 0; n < kBlockSize; ++n) {
      window += out[n].l * out[n].l + out[n].r * out[n].r;
    }
    if (b % 10 == 9) {
      energy.push_back(static_cast<float>(window));
      window = 0.0;
    }
    if (freeze_check && b == 2000) freeze_start = energy.back();
    if (freeze_check && b == 29999) freeze_end = energy.back();
  }
  if (freeze_check) {
    // Average over 1 s windows to smooth modulation.
    double a = 0.0, z = 0.0;
    for (int i = 200; i < 300; ++i) a += energy[i];
    for (int i = 2900; i < 3000; ++i) z += energy[i];
    *freeze_drift = 10.0f * log10f(static_cast<float>(z / a));
    (void)freeze_start;
    (void)freeze_end;
    return 0.0f;
  }
  // Schroeder backward integration, T20 fit (-5 .. -25 dB) x 3.
  std::vector<double> edc(energy.size());
  double sum = 0.0;
  for (size_t i = energy.size(); i-- > 0;) {
    sum += energy[i];
    edc[i] = sum;
  }
  double t5 = -1, t25 = -1;
  for (size_t i = 0; i < edc.size(); ++i) {
    double db = 10.0 * log10(edc[i] / edc[0]);
    if (t5 < 0 && db <= -5.0) t5 = i * 0.01;
    if (t25 < 0 && db <= -25.0) { t25 = i * 0.01; break; }
  }
  if (t25 < 0) return 99.0f;
  return static_cast<float>(3.0 * (t25 - t5));
}

// --- 4. Juno filter ------------------------------------------------------------
static float FilterGainDb(float cutoff_hz, float frequency) {
  static JunoFilter filter;
  filter.Init();
  StereoFrame block[kBlockSize];
  double in_power = 0.0, out_power = 0.0;
  size_t t = 0;
  for (int b = 0; b < 2000; ++b) {
    for (size_t n = 0; n < kBlockSize; ++n, ++t) {
      float x = 0.05f * sinf(6.2831853f * frequency * t / kSampleRate);
      block[n].l = block[n].r = x;
      if (b >= 1000) in_power += x * x;
    }
    filter.Process(block, kBlockSize, cutoff_hz);
    if (b >= 1000) {
      for (size_t n = 0; n < kBlockSize; ++n) out_power += block[n].l * block[n].l;
    }
  }
  return 10.0f * log10f(static_cast<float>(out_power / in_power));
}

// --- 6. Whole chain -------------------------------------------------------------
struct ChainResult {
  float peak_db;        // before output level (limiter input domain)
  float rms_db;
  float max_reduction_db;
  float reduction_time;  // fraction of blocks with > 0.5 dB of reduction
};

static ChainResult RunChain(bool heavy) {
  static Processor processor;
  static Controls controls;
  PanelState state;
  CalibrationData calibration;
  ChordCvCalibration chord_cv;
  const Config& config = kDefaultConfig;
  stmlib::Random::Seed(7);
  DefaultCalibration(&calibration);
  calibration.pitch_scale = 24.0f / (0.3640f - 0.6488f);
  calibration.pitch_offset = 12.0f - calibration.pitch_scale * 0.6488f;
  chord_cv.calibrated = false;
  chord_cv.zero_volt_adc = 0.505f;
  chord_cv.gain = kDefaultCvGain;
  DefaultPanelState(config, &state);
  if (heavy) {
    state.value[PARAM_DELAY_FEEDBACK] = 0.62f;
    state.value[PARAM_DELAY_MIX] = 0.5f;
    state.value[PARAM_REVERB_MIX] = 0.6f;
    state.value[PARAM_REVERB_DECAY] = 0.85f;
    state.value[PARAM_WIDTH] = 0.8f;
    state.value[PARAM_CHORUS_MIX] = 0.5f;
    state.value[PARAM_CHORUS_MODE] = 3.5f / 4.0f;  // ensemble
    state.value[PARAM_DELAY_WOW] = 0.7f;
  }
  processor.Init(delay_buffer, sizeof(delay_buffer), reverb_buffer,
                 predelay_buffer, ensemble_buffer, rotary_buffer, chorus_buffer);
  controls.Init(&config, &calibration, &chord_cv, &state);
  RawInputs raw;
  for (int i = 0; i < clouds::ADC_CHANNEL_LAST; ++i) raw.adc[i] = 0.5f;
  raw.adc[clouds::ADC_SIZE_CV] = raw.adc[clouds::ADC_TEXTURE_CV] =
      raw.adc[clouds::ADC_BLEND_CV] = 0.505f;
  raw.adc[clouds::ADC_DENSITY_POTENTIOMETER_CV] = 0.0f;  // filter open
  raw.adc[clouds::ADC_POSITION_POTENTIOMETER_CV] = 1.0f - 0.6f;
  raw.freeze_gate = raw.trigger_gate = false;
  const float kRoot[4] = { 0.0f, -3.0f / 12.0f, -7.0f / 12.0f, -5.0f / 12.0f };
  const int kChord[4] = { 0, 6, 4, 9 };
  ShortFrame in[kBlockSize], out[kBlockSize];
  memset(in, 0, sizeof(in));
  ChainResult r = { -100.0f, 0.0f, 0.0f, 0.0f };
  double sum = 0.0;
  size_t count = 0, blocks = 0, reduced = 0;
  float output_scale = 32767.0f * config.output_level / 255.0f;
  for (int slot = 0; slot < 4; ++slot) {
    state.slot = slot;
    for (int timbre = 0; timbre < 3; ++timbre) {
      state.slot_value[slot][PARAM_TIMBRE] = timbre * 0.5f;
      state.slot_value[slot][PARAM_CHARACTER] = timbre == 1 ? 1.0f : 0.5f;
      for (int step = 0; step < 4; ++step) {
        raw.adc[clouds::ADC_V_OCT_CV] = 0.7912f - 0.1424f * kRoot[step];
        state.slot_value[slot][PARAM_CHORD] = (kChord[step] + 0.5f) / 12.0f;
        for (int ms = 0; ms < 1500; ++ms) {
          controls.Process(raw, processor.max_delay());
          processor.Process(controls.params(), config, in, out, kBlockSize);
          float gr = processor.master().gain_reduction();
          ++blocks;
          if (gr > 0.0559f) ++reduced;  // 0.5 dB
          r.max_reduction_db = std::max(r.max_reduction_db, -Db(1.0f - gr));
          for (size_t n = 0; n < kBlockSize; ++n) {
            float l = out[n].l / output_scale, rr = out[n].r / output_scale;
            r.peak_db = std::max(r.peak_db, Db(std::max(fabsf(l), fabsf(rr))));
            sum += 0.5 * (l * l + rr * rr);
            ++count;
          }
        }
      }
    }
  }
  r.rms_db = 10.0f * log10f(static_cast<float>(sum / count));
  r.reduction_time = static_cast<float>(reduced) / blocks;
  return r;
}

int main() {
  InitSineTable();
  printf("1. delay feedback knob -> repeats (to -24 dB)\n");
  const float kKnob[] = { 0.0f, 0.1f, 0.2f, 0.3f, 0.4f, 0.5f, 0.6f, 0.65f };
  const char* kClock[] = { "7:00", "8:00", "9:00", "10:00", "11:00", "noon",
                           "1:00", "1:30" };
  int repeats[8];
  for (int i = 0; i < 8; ++i) {
    repeats[i] = CountRepeats(kKnob[i]);
    printf("    %-6s (%.2f): gain %.3f  repeats %d\n", kClock[i], kKnob[i],
           TapeDelay::FeedbackGain(kKnob[i]), repeats[i]);
  }
  Check(repeats[0] == 0, "fully left: single echo, no repeats");
  Check(repeats[1] == 1, "8 o'clock: 1 repeat");
  Check(repeats[2] == 2, "9 o'clock: 2 repeats");
  Check(repeats[3] == 3, "10 o'clock: 3 repeats");
  Check(repeats[4] == 4, "11 o'clock: 4 repeats");
  Check(repeats[6] >= 9 && repeats[6] <= 13, "1 o'clock: about 10 repeats");
  bool monotonic = true;
  for (int i = 1; i < 8; ++i) monotonic = monotonic && repeats[i] >= repeats[i - 1];
  Check(monotonic, "repeats never decrease as the knob turns");
  Check(TapeDelay::FeedbackGain(0.7f) >= 0.999f, "2 o'clock: endless");
  Check(TapeDelay::FeedbackGain(1.0f) <= 1.121f, "full: loop gain capped at 1.12");

  printf("2. delay storage (12-bit float), 1 kHz sine SNR\n");
  const float kLevels[] = { 0.5f, 0.125f, 0.03f, 0.008f };
  float snr[4];
  for (int i = 0; i < 4; ++i) {
    snr[i] = CodecSnrDb(kLevels[i]);
    printf("    %6.1f dBFS: SNR %.1f dB (noise %.1f dBFS)\n", Db(kLevels[i]),
           snr[i], Db(kLevels[i]) - snr[i]);
  }
  Check(snr[0] > 60.0f && snr[1] > 60.0f, "loud signals > 60 dB SNR");
  Check(Db(kLevels[3]) - snr[3] < -75.0f, "quiet tails: noise floor below -75 dBFS");

  printf("3. plate reverb\n");
  const float kDecay[] = { 0.0f, 0.25f, 0.5f, 0.75f, 0.9f };
  float rt[5];
  for (int i = 0; i < 5; ++i) {
    rt[i] = MeasureRt60(kDecay[i], false, NULL);
    printf("    decay %.2f: target RT60 %.1f s, measured %.1f s\n", kDecay[i],
           PlateReverb::DecaySeconds(kDecay[i]), rt[i]);
  }
  bool rt_ok = true;
  for (int i = 0; i < 4; ++i) {
    float target = PlateReverb::DecaySeconds(kDecay[i]);
    rt_ok = rt_ok && rt[i] > 0.6f * target && rt[i] < 1.5f * target;
  }
  Check(rt_ok, "RT60 within -40% / +50% of the knob's target (0.8 .. 9 s)");
  bool rt_close = true;
  for (int i = 1; i < 5; ++i) {
    float target = PlateReverb::DecaySeconds(kDecay[i]);
    rt_close = rt_close && fabsf(rt[i] / target - 1.0f) < 0.15f;
  }
  Check(rt_close, "RT60 within 15% of the knob's target from 1.8 s up");
  bool rt_mono = true;
  for (int i = 1; i < 5; ++i) rt_mono = rt_mono && rt[i] > rt[i - 1];
  Check(rt_mono, "RT60 grows with the decay knob");
  float drift;
  MeasureRt60(0.5f, true, &drift);
  printf("    freeze: energy change over 27 s %.1f dB\n", drift);
  Check(drift > -1.5f && drift < 0.5f, "freeze holds the tail (within 1.5 dB over 27 s)");

  printf("4. Juno filter\n");
  float dc = FilterGainDb(1000.0f, 30.0f);
  float at_cutoff = FilterGainDb(1000.0f, 1000.0f);
  float octave_above = FilterGainDb(1000.0f, 2000.0f);
  float open_8k = FilterGainDb(14400.0f, 8000.0f);
  printf("    1 kHz cutoff: 30 Hz %.2f dB, 1 kHz %.2f dB, 2 kHz %.2f dB\n", dc,
         at_cutoff, octave_above);
  printf("    open (14.4 kHz): 8 kHz %.2f dB\n", open_8k);
  Check(fabsf(dc) < 0.5f, "passband gain compensated (bass kept)");
  Check(at_cutoff < -1.0f && at_cutoff > -6.0f, "gentle resonance: no peak at the cutoff");
  Check(octave_above < -15.0f, "24 dB/oct slope above the cutoff");
  Check(open_8k > -1.0f, "fully open: transparent to 8 kHz");

  printf("5. master\n");
  {
    static Master master;
    master.Init();
    MasterParams p = { 0.5f, 0.5f, 0.5f, 0.0f };
    StereoFrame block[kBlockSize];
    float max_error = 0.0f;
    std::vector<float> history;
    size_t t = 0;
    for (int b = 0; b < 200; ++b) {
      for (size_t n = 0; n < kBlockSize; ++n, ++t) {
        float x = 0.4f * sinf(6.2831853f * 440.0f * t / kSampleRate);
        history.push_back(x);
        block[n].l = x;
        block[n].r = -0.5f * x;
      }
      master.Process(p, block, kBlockSize);
      if (b > 10) {
        for (size_t n = 0; n < kBlockSize; ++n) {
          float expected = history[b * kBlockSize + n - kBlockSize];
          max_error = std::max(max_error, fabsf(block[n].l - expected));
        }
      }
    }
    printf("    neutral settings: max deviation %.2e\n", max_error);
    Check(max_error < 1e-5f, "volume noon, width noon, tape 0, filter noon: transparent (1 ms delay)");
    master.Init();
    float peak = 0.0f;
    for (int b = 0; b < 400; ++b) {
      for (size_t n = 0; n < kBlockSize; ++n, ++t) {
        float x = 2.5f * sinf(6.2831853f * 440.0f * t / kSampleRate);
        block[n].l = block[n].r = x;
      }
      master.Process(p, block, kBlockSize);
      for (size_t n = 0; n < kBlockSize; ++n) peak = std::max(peak, fabsf(block[n].l));
    }
    printf("    +8 dBFS input: output peak %.2f dBFS\n", Db(peak));
    Check(peak <= kLimiterThreshold + 1e-4f, "limiter ceiling -1 dBFS, never clips");
    // Full volume (+6 dB) and full tape on a hot signal: still limited.
    MasterParams loud = { 1.0f, 1.0f, 0.5f, 1.0f };
    master.Init();
    peak = 0.0f;
    bool finite = true;
    for (int b = 0; b < 400; ++b) {
      for (size_t n = 0; n < kBlockSize; ++n, ++t) {
        float x = 0.9f * sinf(6.2831853f * 440.0f * t / kSampleRate);
        block[n].l = x;
        block[n].r = -x;
      }
      master.Process(loud, block, kBlockSize);
      for (size_t n = 0; n < kBlockSize; ++n) {
        peak = std::max(peak, std::max(fabsf(block[n].l), fabsf(block[n].r)));
        finite = finite && std::isfinite(block[n].l);
      }
    }
    printf("    volume max + tape max + width max: output peak %.2f dBFS\n", Db(peak));
    Check(finite && peak <= kLimiterThreshold + 1e-4f, "full volume and tape never clip");
  }

  printf("5b. chorus\n");
  {
    static float buffer[2 * kChorusBufferSize];
    static Chorus chorus;
    chorus.Init(buffer);
    ChorusParams p = { 0.35f, 0.5f, 0.5f, CHORUS_MODE_I, 0.0f };
    StereoFrame block[kBlockSize];
    size_t t = 0;
    float max_error = 0.0f;
    for (int b = 0; b < 100; ++b) {
      for (size_t n = 0; n < kBlockSize; ++n, ++t) {
        block[n].l = 0.3f * sinf(6.2831853f * 220.0f * t / kSampleRate);
        block[n].r = 0.3f * sinf(6.2831853f * 330.0f * t / kSampleRate);
      }
      StereoFrame copy[kBlockSize];
      memcpy(copy, block, sizeof(copy));
      chorus.Process(p, block, kBlockSize);
      for (size_t n = 0; n < kBlockSize; ++n) {
        max_error = std::max(max_error, fabsf(block[n].l - copy[n].l));
      }
    }
    Check(max_error == 0.0f, "mix 0: chorus bypassed (bit-transparent)");
    bool finite = true;
    float min_corr = 1.0f;
    for (int mode = 0; mode < CHORUS_MODE_LAST; ++mode) {
      p.mode = mode;
      p.mix = 1.0f;
      p.depth = 1.0f;
      p.rate = 1.0f;
      double ll = 0, rr = 0, lr = 0;
      for (int b = 0; b < 2000; ++b) {
        for (size_t n = 0; n < kBlockSize; ++n, ++t) {
          float x = 0.3f * sinf(6.2831853f * 220.0f * t / kSampleRate);
          block[n].l = block[n].r = x;
        }
        chorus.Process(p, block, kBlockSize);
        for (size_t n = 0; n < kBlockSize; ++n) {
          finite = finite && std::isfinite(block[n].l) && fabsf(block[n].l) < 1.0f;
          if (b > 500) {
            ll += block[n].l * block[n].l;
            rr += block[n].r * block[n].r;
            lr += block[n].l * block[n].r;
          }
        }
      }
      float corr = static_cast<float>(lr / sqrt(ll * rr));
      printf("    mode %d, full wet: L/R correlation of a mono input %.2f\n", mode, corr);
      min_corr = std::min(min_corr, corr);
    }
    Check(finite, "all modes finite and bounded at full rate and depth");
    Check(min_corr < 0.95f, "chorus widens a mono input (L/R decorrelated)");
  }

  printf("6. whole chain (all engines, 3 timbres, chord changes)\n");
  ChainResult normal = RunChain(false);
  printf("    default FX: peak %.1f dBFS, RMS %.1f dBFS, limiter max %.1f dB, active %.1f%% of the time\n",
         normal.peak_db, normal.rms_db, normal.max_reduction_db, 100.0f * normal.reduction_time);
  ChainResult heavy = RunChain(true);
  printf("    heavy FX:   peak %.1f dBFS, RMS %.1f dBFS, limiter max %.1f dB, active %.1f%% of the time\n",
         heavy.peak_db, heavy.rms_db, heavy.max_reduction_db, 100.0f * heavy.reduction_time);
  Check(normal.peak_db <= -1.0f + 0.01f && heavy.peak_db <= -1.0f + 0.01f,
        "never above the -1 dBFS ceiling");
  Check(normal.reduction_time < 0.01f, "default settings: limiter idle > 99% of the time");
  Check(heavy.max_reduction_db < 4.0f, "heavy settings: limiter reduction < 4 dB");

  printf("%s (%d failure%s)\n", failures ? "FAILED" : "PASSED", failures,
         failures == 1 ? "" : "s");
  return failures ? 1 : 0;
}
