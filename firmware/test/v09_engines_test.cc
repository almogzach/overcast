// Overcast — the v0.9 engines must keep v0.9's sound exactly.
//
// Renders Strings, Organ, Choir and FM through Synth over 72 settings (3
// TIMBRE x 3 CHARACTER x drone/triggered, chord and root changes, filter,
// envelopes, drift, glide) and compares a hash of every output sample with
// the same render made from the v0.9 release (branch main, built with this
// file and the same flags). A change that alters these engines in any way
// (filter, envelope, random sequence, ...) fails here; v1.0 beta 6 lowered
// the filter drive and Zach heard the Strings and Choir go muddy.
//
//   bash poly4/test/build_host.sh v09_engines_test
//   build/poly4_test/v09_engines_test

#include <cstdio>
#include <cstring>

#include "stmlib/utils/random.h"

#include "poly4/config.h"
#include "poly4/dsp/processor.h"
#include "poly4/dsp/synth.h"

using namespace poly4;

// FNV-1a 64 of the v0.9 render (27,648,000 bytes of float32 stereo).
static const uint64_t kV09Hash = 0xf6e9ccd2b0e1b56aULL;

static float ensemble_buffer[kEnsembleBufferSize];
static float rotary_buffer[kRotaryBufferSize];

int main() {
  InitSineTable();
  static Synth synth;
  uint64_t hash = 0xcbf29ce484222325ULL;
  int cases = 0;
  for (int e = 0; e < 4; ++e) {
    uint64_t engine_hash = 0xcbf29ce484222325ULL;
    for (int t = 0; t < 3; ++t) for (int c = 0; c < 3; ++c) for (int mode = 0; mode < 2; ++mode) {
      stmlib::Random::Seed(0x1234 + cases);
      synth.Init(ensemble_buffer, rotary_buffer);
      SynthParams p;
      memset(&p, 0, sizeof(p));
      p.engine = e;
      p.timbre = t * 0.45f + 0.05f;
      p.character = c * 0.45f + 0.05f;
      p.spread = 0.6f;
      p.drift = mode ? 0.4f : 0.1f;
      p.attack = mode ? 0.05f : 0.35f;
      p.release = mode ? 0.3f : 0.6f;
      p.cutoff = 0.4f + 0.3f * c;
      p.env_filter = mode ? 0.5f : 0.0f;
      p.table = mode;
      p.voicing = mode ? VOICING_OPEN : VOICING_INVERSION_2;
      p.glide = (e == 2 && mode) ? 0.3f : 0.0f;
      StereoFrame out[kBlockSize];
      for (int b = 0; b < 1500; ++b) {
        int phase = b / 250;
        p.root = 36.0f + 5.0f * (phase % 3);
        p.chord = (phase * 3) % 12;
        if (mode == 0) {
          p.drone = true;
          p.gate = false;
          p.trigger = false;
        } else {
          p.drone = false;
          p.gate = (b % 250) < 120;
          p.trigger = (b % 250) == 0;
        }
        synth.Render(p, kDefaultConfig, out, kBlockSize);
        const uint8_t* bytes = reinterpret_cast<const uint8_t*>(out);
        for (size_t i = 0; i < sizeof(out); ++i) {
          hash = (hash ^ bytes[i]) * 0x100000001b3ULL;
          engine_hash = (engine_hash ^ bytes[i]) * 0x100000001b3ULL;
        }
      }
      ++cases;
    }
    printf("engine %d: %016llx\n", e, static_cast<unsigned long long>(engine_hash));
  }
  bool ok = hash == kV09Hash;
  printf("%d settings, hash %016llx: %s\n", cases, static_cast<unsigned long long>(hash),
         ok ? "identical to v0.9" : "DIFFERS FROM v0.9");
  return ok ? 0 : 1;
}
