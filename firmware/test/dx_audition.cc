// Overcast — renders DX7 voices through the synth, for curating banks and
// for audition files.
//
//   dx_audition note  <voices.bin> <out.f32> [midi]  one note (C4), held 2 s
//   dx_audition chord <voices.bin> <out.f32>   Cmaj7 chord (open, root C3),
//                                              2.5 s held + 1 s released
//
// voices.bin: packed 128-byte DX7 voices, back to back. Output: mono float32
// at 32 kHz, before kSynthGain, the voices one after another (no gaps).

#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>

#include "stmlib/utils/random.h"

#include "poly4/config.h"
#include "poly4/dsp/synth.h"

using namespace poly4;

static float ensemble_buffer[kEnsembleBufferSize];
static float rotary_buffer[kRotaryBufferSize];
static uint8_t bank[kDxBankSize];

int main(int argc, char** argv) {
  if (argc < 4) {
    fprintf(stderr, "usage: dx_audition note|chord voices.bin out.f32\n");
    return 1;
  }
  bool chord = std::string(argv[1]) == "chord";
  FILE* in = fopen(argv[2], "rb");
  FILE* out = fopen(argv[3], "wb");
  if (!in || !out) return 1;
  std::vector<uint8_t> voices;
  uint8_t buffer[kDxVoiceSize];
  while (fread(buffer, 1, kDxVoiceSize, in) == kDxVoiceSize) {
    voices.insert(voices.end(), buffer, buffer + kDxVoiceSize);
  }
  size_t count = voices.size() / kDxVoiceSize;
  static Synth synth;
  // Note mode: chord 0 of table 0 becomes a unison, so voice 0 plays C4.
  static Config config;
  config = kDefaultConfig;
  if (!chord) {
    for (int v = 0; v < kNumVoices; ++v) config.chord_table[0][0][v] = 0;
  }
  for (size_t i = 0; i < count; ++i) {
    memcpy(bank, &voices[i * kDxVoiceSize], kDxVoiceSize);
    stmlib::Random::Seed(0x5eed);
    synth.Init(ensemble_buffer, rotary_buffer);
    synth.set_trim_enabled(false);
    synth.set_deterministic(true);
    if (!chord) synth.set_solo_voice(0);
    SynthParams p;
    memset(&p, 0, sizeof(p));
    p.root = chord ? 48.0f : (argc > 4 ? atof(argv[4]) : 60.0f);
    p.table = 0;
    p.chord = 0;                 // table 0 (Lush): maj7
    p.voicing = chord ? VOICING_OPEN : VOICING_CLOSE;
    p.engine = ENGINE_DX;
    p.timbre = 0.5f / kDxVoicesPerBank;
    p.character = 0.5f;
    p.spread = 0.7f;
    p.attack = 0.0f;
    p.release = 0.55f;
    p.cutoff = 1.0f;
    p.bank = bank;
    p.drone = true;
    int held = chord ? 2500 : 2000;
    int total = chord ? 3500 : 2000;
    StereoFrame frames[kBlockSize];
    float mono[kBlockSize];
    for (int b = 0; b < total; ++b) {
      p.drone = b < held;
      synth.Render(p, config, frames, kBlockSize);
      for (size_t n = 0; n < kBlockSize; ++n) {
        mono[n] = 0.5f * (frames[n].l + frames[n].r);
      }
      fwrite(mono, sizeof(float), kBlockSize, out);
    }
  }
  fclose(out);
  fclose(in);
  fprintf(stderr, "rendered %zu voices\n", count);
  return 0;
}
