// Overcast — headroom check: how hard each engine drives the saturators in
// the synth (the DX7 engine's soft clipper, the Juno filter's input
// saturator), and how much distortion they add.
//
// Distortion is measured directly: every setting is rendered twice, once as
// on the module and once with the saturators made linear (POLY4_PROBES
// build), and the difference is the distortion they add (SDR, dB: signal
// over difference; higher is cleaner).
//
// Usage (from the eurorack root):
//   bash poly4/test/build_headroom.sh
//   build/poly4_test/headroom_test            all engines + every DX7 voice
//   build/poly4_test/headroom_test --dx       DX7 voices only (CSV)
//   build/poly4_test/headroom_test --calibrate-dx poly4/dsp/dx/dx_voice_trim.inc

#include <cmath>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>
#include <algorithm>

#include "stmlib/utils/random.h"

#include "poly4/config.h"
#include "poly4/dsp/synth.h"

namespace poly4 {
float g_probe_peak[PROBE_LAST];
bool g_linear_saturators = false;
}  // namespace poly4

using namespace poly4;

static float ensemble_buffer[2][kEnsembleBufferSize];
static float rotary_buffer[2][kRotaryBufferSize];

struct Result {
  float rms_db;     // synth output RMS (before kSynthGain)
  float peak_db;    // synth output peak
  float clip_peak;  // peak |x| into the DX7 soft clipper (1.5 = flat)
  float sat_peak;   // peak |u| into the filter saturator (x 0.35 inside)
  float sdr_db;     // signal / distortion added by the saturators
  float dc_db;      // |mean| over RMS (dB): DC offset
  float early_db;   // RMS of the first 400 ms (loudness of the attack)
};

static SynthParams Params(int engine, const uint8_t* bank, float timbre,
                          float character, float root, int chord, int voicing) {
  SynthParams p;
  memset(&p, 0, sizeof(p));
  p.root = root;
  p.table = 0;
  p.chord = chord;
  p.voicing = voicing;
  p.engine = engine;
  p.timbre = timbre;
  p.character = character;
  p.spread = 0.7f;
  p.drift = 0.0f;
  p.attack = 0.0f;
  p.release = 0.5f;
  p.cutoff = 1.0f;
  p.drone = true;
  p.bank = bank;
  return p;
}

// Renders one setting (3 roots x 2 chords x open and close voicings) twice:
// with and without the saturators.
static Result Measure(int engine, const uint8_t* bank, float timbre,
                      float character, int blocks, int skip,
                      bool voice_trim = true) {
  static const float kRoot[3] = { 36.0f, 48.0f, 60.0f };
  static const int kChord[2] = { 0, 5 };
  static Synth synth[2];
  double signal = 0.0, error = 0.0, power = 0.0, mean = 0.0, early = 0.0;
  size_t early_count = 0;
  size_t count = 0;
  float peak = 0.0f;
  for (int i = 0; i < PROBE_LAST; ++i) g_probe_peak[i] = 0.0f;
  static const int kVoicing[2] = { VOICING_OPEN, VOICING_CLOSE };
  for (int r = 0; r < 3; ++r) {
    for (int c = 0; c < 4; ++c) {
      SynthParams p = Params(engine, bank, timbre, character, kRoot[r], kChord[c / 2],
                             kVoicing[c % 2]);
      for (int s = 0; s < 2; ++s) {
        stmlib::Random::Seed(0x5eed);
        synth[s].Init(ensemble_buffer[s], rotary_buffer[s]);
        synth[s].mutable_dx()->set_voice_trim_enabled(voice_trim);
      }
      StereoFrame out[2][kBlockSize];
      for (int b = 0; b < blocks; ++b) {
        float saved[PROBE_LAST];
        memcpy(saved, g_probe_peak, sizeof(saved));
        stmlib::Random::Seed(0x21 + b);
        g_linear_saturators = true;
        synth[1].Render(p, kDefaultConfig, out[1], kBlockSize);
        memcpy(g_probe_peak, saved, sizeof(saved));  // probes: real run only
        stmlib::Random::Seed(0x21 + b);
        g_linear_saturators = false;
        synth[0].Render(p, kDefaultConfig, out[0], kBlockSize);
        if (b < skip) continue;
        for (size_t n = 0; n < kBlockSize; ++n) {
          float dl = out[0][n].l - out[1][n].l;
          float dr = out[0][n].r - out[1][n].r;
          signal += out[1][n].l * out[1][n].l + out[1][n].r * out[1][n].r;
          error += dl * dl + dr * dr;
          power += 0.5 * (out[0][n].l * out[0][n].l + out[0][n].r * out[0][n].r);
          mean += 0.5 * (out[0][n].l + out[0][n].r);
          if (b - skip < 400) {
            early += 0.5 * (out[0][n].l * out[0][n].l + out[0][n].r * out[0][n].r);
            ++early_count;
          }
          peak = std::max(peak, std::max(fabsf(out[0][n].l), fabsf(out[0][n].r)));
          ++count;
        }
      }
    }
  }
  Result result;
  result.rms_db = 10.0f * log10f(static_cast<float>(power / count) + 1e-20f);
  result.early_db = 10.0f * log10f(static_cast<float>(early / early_count) + 1e-20f);
  result.peak_db = 20.0f * log10f(peak + 1e-10f);
  result.clip_peak = g_probe_peak[PROBE_DX_CLIP];
  result.sat_peak = g_probe_peak[PROBE_FILTER_SAT];
  result.sdr_db = 10.0f * log10f(static_cast<float>(signal / (error + 1e-30)));
  result.dc_db = 20.0f * log10f(fabsf(static_cast<float>(mean / count)) + 1e-12f) - result.rms_db;
  return result;
}

static const char* kEngineNames[ENGINE_LAST] = {
  "strings", "organ", "choir", "fm", "dx7"
};

static std::string VoiceName(const uint8_t* bank, int index) {
  std::string name(reinterpret_cast<const char*>(bank + index * kDxVoiceSize + 118), 10);
  for (size_t i = 0; i < name.size(); ++i) {
    if (name[i] < 32 || name[i] > 126) name[i] = ' ';
  }
  return name;
}

static void DxVoices(bool csv) {
  if (csv) {
    printf("bank,index,name,rms_mid,peak_mid,clip_mid,sat_mid,sdr_mid,"
           "rms_bright,peak_bright,clip_bright,sat_bright,sdr_bright,dc_mid\n");
  }
  std::vector<float> worst;
  for (int bank = 0; bank < kNumDxBuiltInBanks; ++bank) {
    for (int i = 0; i < kDxVoicesPerBank; ++i) {
      float timbre = (i + 0.5f) / kDxVoicesPerBank;
      Result mid = Measure(ENGINE_DX, kDxBuiltInBanks[bank], timbre, 0.5f, 1000, 0);
      Result bright = Measure(ENGINE_DX, kDxBuiltInBanks[bank], timbre, 1.0f, 1000, 0);
      std::string name = VoiceName(kDxBuiltInBanks[bank], i);
      if (csv) {
        printf("%d,%d,%s,%.2f,%.2f,%.3f,%.3f,%.1f,%.2f,%.2f,%.3f,%.3f,%.1f,%.1f\n",
               bank, i, name.c_str(),
               mid.rms_db, mid.peak_db, mid.clip_peak, mid.sat_peak, mid.sdr_db,
               bright.rms_db, bright.peak_db, bright.clip_peak, bright.sat_peak,
               bright.sdr_db, mid.dc_db);
      } else {
        printf("  bank %d voice %2d %s  rms %6.1f  clip-in %.2f / %.2f  "
               "filter-in %.2f / %.2f  SDR %5.1f / %5.1f dB  DC %.0f dB\n",
               bank, i, name.c_str(), mid.rms_db, mid.clip_peak, bright.clip_peak,
               mid.sat_peak, bright.sat_peak, mid.sdr_db, bright.sdr_db, mid.dc_db);
      }
      fflush(stdout);
      worst.push_back(std::min(mid.sdr_db, bright.sdr_db));
    }
  }
  std::sort(worst.begin(), worst.end());
  fprintf(stderr, "DX7: worst SDR %.1f dB, 10%% %.1f, median %.1f\n",
          worst.front(), worst[worst.size() / 10], worst[worst.size() / 2]);
}

static void Engines() {
  for (int e = 0; e < ENGINE_LAST; ++e) {
    if (e == ENGINE_DX) continue;
    float worst_sdr = 1000.0f, worst_sat = 0.0f, worst_peak = -100.0f, worst_dc = -200.0f;
    float at_t = 0.0f, at_c = 0.0f;
    for (int c = 0; c < 9; ++c) {
      for (int t = 0; t < 9; ++t) {
        Result r = Measure(e, NULL, t / 8.0f, c / 8.0f, 1000, 400);
        if (r.sdr_db < worst_sdr) {
          worst_sdr = r.sdr_db;
          at_t = t / 8.0f;
          at_c = c / 8.0f;
        }
        worst_sat = std::max(worst_sat, r.sat_peak);
        worst_peak = std::max(worst_peak, r.peak_db);
        worst_dc = std::max(worst_dc, r.dc_db);
      }
    }
    printf("%-8s worst SDR %5.1f dB (TIMBRE %.2f CHARACTER %.2f), "
           "filter-in peak %.2f, output peak %.1f dBFS, DC %.0f dB under RMS\n",
           kEngineNames[e], worst_sdr, at_t, at_c, worst_sat, worst_peak, -worst_dc);
    fflush(stdout);
  }
}

// Per-voice levels of the built-in DX7 banks: each voice is set to the
// reference loudness (chord RMS over the first second after the strike, 3
// roots x 2 chords x 2 voicings, CHARACTER at noon), but never so loud that
// its chords
// drive the engine's clipper past kClipTarget at full CHARACTER.
static const float kReferenceDb = -10.0f;
static const float kClipTarget = 0.7f;   // the clipper is linear to 0.9
// Chord peaks at the synth output stay under this, so the master limiter
// (-1 dBFS after kSynthGain and the effects) never has to act on a DX7 voice:
// a peaky voice (E.PIANO 3, GUIT ACOUS) set by RMS alone drove it 3 to 7 dB
// into the limiter on every strike, which also made it sound quieter.
static const float kPeakTargetDb = 3.0f;
// A quiet voice is not lifted more than this: its breath noise would come up
// with it (beta 6 lifted some by 12 dB).
static const float kMaxBoostDb = 6.0f;
static const float kMaxCutDb = -24.0f;

static int CalibrateDx(const char* path) {
  FILE* f = fopen(path, "w");
  if (!f) return 1;
  fprintf(f, "// Generated by poly4/test/headroom_test.cc --calibrate-dx. Do not edit.\n");
  fprintf(f, "// Level of each built-in DX7 voice, quarter dB: %.0f dB RMS (before\n",
          kReferenceDb);
  fprintf(f, "// kSynthGain) with chord peaks under %.2f into the engine's clipper and\n",
          kClipTarget);
  fprintf(f, "// under %+.1f dB at the synth output (the master limiter stays idle).\n",
          kPeakTargetDb);
  fprintf(f, "const int8_t kDxVoiceTrim[kNumDxBuiltInBanks][kDxVoicesPerBank] = {\n");
  int capped = 0;
  for (int bank = 0; bank < kNumDxBuiltInBanks; ++bank) {
    fprintf(f, "  {");
    for (int i = 0; i < kDxVoicesPerBank; ++i) {
      float timbre = (i + 0.5f) / kDxVoicesPerBank;
      Result mid = Measure(ENGINE_DX, kDxBuiltInBanks[bank], timbre, 0.5f, 1000, 0, false);
      Result bright = Measure(ENGINE_DX, kDxBuiltInBanks[bank], timbre, 1.0f, 1000, 0, false);
      // Loudness: the average of the first 400 ms and the first second, so a
      // struck voice (piano, pluck) is judged on its attack as well as its
      // body; for a sustained voice the two are the same.
      float level = 0.5f * (mid.rms_db + mid.early_db);
      float db = kReferenceDb - level;
      float peak = std::max(mid.clip_peak, bright.clip_peak);
      // Clipper headroom up to full CHARACTER; limiter headroom at noon.
      float cap_db = std::min(20.0f * log10f(kClipTarget / peak),
                              kPeakTargetDb - mid.peak_db);
      if (cap_db < db) {
        db = cap_db;
        ++capped;
      }
      if (db > kMaxBoostDb) db = kMaxBoostDb;
      if (db < kMaxCutDb) db = kMaxCutDb;
      int q = static_cast<int>(floorf(db * 4.0f + 0.5f));
      if (q > 127) q = 127;
      if (q < -128) q = -128;
      fprintf(f, "%s%d", i ? ", " : "", q);
      fprintf(stderr, "bank %d voice %2d %s  level %6.1f dB  peak %+5.1f dB  clip-in %.2f  "
              "trim %+5.2f dB%s\n",
              bank, i, VoiceName(kDxBuiltInBanks[bank], i).c_str(), level,
              mid.peak_db, peak, q * 0.25f,
              q * 0.25f < kReferenceDb - level - 0.2f ? "  (limited)" : "");
    }
    fprintf(f, "},\n");
  }
  fprintf(f, "};\n");
  fclose(f);
  fprintf(stderr, "%d voices limited by headroom\n", capped);
  return 0;
}

int main(int argc, char** argv) {
  if (argc > 2 && std::string(argv[1]) == "--calibrate-dx") {
    return CalibrateDx(argv[2]);
  }
  bool dx_only = argc > 1 && std::string(argv[1]) == "--dx";
  bool engines_only = argc > 1 && std::string(argv[1]) == "--engines";
  if (!dx_only) Engines();
  if (!engines_only) DxVoices(dx_only);
  return 0;
}
