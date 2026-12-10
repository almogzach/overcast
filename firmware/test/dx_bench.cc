// Overcast — ARM micro-benchmark of the DX7 engine alone (cpu_estimate model).
#include <cstring>

#include "poly4/dsp/dx_engine.h"

using namespace poly4;

extern "C" {
extern uint32_t _sidata, _sdata, _edata, _sbss, _ebss;
void __libc_init_array();
}

namespace poly4 {
float lut_sine_ram[kSineLutSize + 1] __attribute__((section(".ccmdata")));
}

static DxEngine engine;
static StereoFrame out[kBlockSize];
static float mono[kBlockSize];
static VoiceRender r;
int __errno;
extern "C" void _init() { }

extern "C" void bench_init() {
  uint32_t* src = &_sidata;
  for (uint32_t* dst = &_sdata; dst < &_edata; ) *dst++ = *src++;
  for (uint32_t* dst = &_sbss; dst < &_ebss; ) *dst++ = 0;
  __libc_init_array();
  memcpy(lut_sine_ram, lut_sine, sizeof(lut_sine_ram));
  engine.Init();
  static const float notes[4] = { 36.0f, 43.0f, 47.0f, 50.0f };
  for (int v = 0; v < kNumVoices; ++v) {
    r.frequency[v] = 100.0f;
    r.pan_l[v] = r.pan_r[v] = 0.7f;
    r.gain[v] = 1.0f;
    r.gain_increment[v] = 0.0f;
    r.note[v] = notes[v];
    r.strike[v] = false;
  }
  r.character = 0.5f;
  r.envelope = 1.0f;
  r.gate = true;
}

// bank 0..2, patch 0..31; strike: 1 = strike all four voices in the first
// block (and change patch), else sustain.
extern "C" void bench_run(int bank, int patch, int blocks, int strike) {
  r.bank = kDxBuiltInBanks[bank];
  r.timbre = (static_cast<float>(patch) + 0.5f) / 32.0f;
  for (int b = 0; b < blocks; ++b) {
    for (int v = 0; v < kNumVoices; ++v) r.strike[v] = strike && b == 0;
    engine.Render(r, out, mono, kBlockSize);
  }
}

int main() { return 0; }
