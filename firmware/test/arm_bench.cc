// Poly-4 — ARM benchmark image (runs in an emulator, see cpu_estimate.py).
// Same sources and compiler flags as the firmware, without the drivers.

#include <cstring>

#include "poly4/config.h"
#include "poly4/controls.h"
#include "poly4/dsp/processor.h"
#include "poly4/persistent.h"

using namespace poly4;

extern "C" {
extern uint32_t _sidata, _sdata, _edata, _sbss, _ebss;
void __libc_init_array();
}

static uint8_t delay_buffer[38912 * 3];
static int16_t reverb_buffer[kPlateBufferSize] __attribute__((section(".ccmdata")));
static int16_t predelay_buffer[kPredelaySize] __attribute__((section(".ccmdata")));
static float ensemble_buffer[kEnsembleBufferSize] __attribute__((section(".ccmdata")));
static float rotary_buffer[kRotaryBufferSize] __attribute__((section(".ccmdata")));
static float chorus_buffer[2 * kChorusBufferSize] __attribute__((section(".ccmdata")));

static Processor processor;
static Config bench_config;
static Controls controls;
static PanelState state;
static CalibrationData calibration;
static ChordCvCalibration chord_cv;
static ShortFrame in[kBlockSize];
static ShortFrame out[kBlockSize];
static RawInputs raw;

int __errno;
extern "C" void _init() { }

extern "C" void bench_init() {
  uint32_t* src = &_sidata;
  for (uint32_t* dst = &_sdata; dst < &_edata; ) *dst++ = *src++;
  for (uint32_t* dst = &_sbss; dst < &_ebss; ) *dst++ = 0;
  __libc_init_array();
  bench_config = GetConfig();
  const Config& config = bench_config;
  DefaultCalibration(&calibration);
  DefaultPanelState(config, &state);
  chord_cv.calibrated = false;
  chord_cv.zero_volt_adc = 0.505f;
  chord_cv.gain = kDefaultCvGain;
  processor.Init(delay_buffer, sizeof(delay_buffer), reverb_buffer,
                 predelay_buffer, ensemble_buffer, rotary_buffer, chorus_buffer);
  controls.Init(&config, &calibration, &chord_cv, &state);
  for (int i = 0; i < clouds::ADC_CHANNEL_LAST; ++i) raw.adc[i] = 0.5f;
  raw.adc[clouds::ADC_DENSITY_POTENTIOMETER_CV] = 0.0f;  // filter open
  raw.freeze_gate = raw.trigger_gate = false;
}

// engine: slot 0..3; pattern: 1 = reverse delay; timbre: 0..255;
// extra: bit 0 = freeze, bits 8..15 = character (0..255), bit 16 = heavy FX
// (ensemble chorus, wow and flutter, tape, DJ filter), bit 17 = DX7: a new
// voice every block (patch setup + strike), bit 18 = triggered, a trigger
// every other block, no strum (all four voices struck at once), bits 20..22
// = DX7 bank + 1 for slot 4 (0 = factory), bits 24..26 = engine + 1 for the
// slot (0 = factory).
extern "C" void bench_run(int engine, int pattern, int timbre, int blocks,
                          int extra) {
  const Config& config = bench_config;
  int bank = (extra >> 20) & 7;
  if (bank) bench_config.slot_bank[3] = bank - 1;
  int engine_override = (extra >> 24) & 7;
  bench_config.slot_engine[engine] = engine_override
      ? engine_override - 1 : GetConfig().slot_engine[engine];
  bench_config.slot_wave[engine] = (extra >> 27) & 3;  // bits 27..28: Strings waveform
  bool alternate = (extra & 0x20000) != 0;
  bool hammer = (extra & 0x40000) != 0;
  bench_config.slot_strum[engine] = hammer ? 0 : GetConfig().slot_strum[engine];
  bool heavy = (extra & 0x10000) != 0;
  state.slot = engine;
  state.slot_value[engine][PARAM_TIMBRE] = static_cast<float>(timbre) / 255.0f;
  state.slot_value[engine][PARAM_CHARACTER] =
      static_cast<float>((extra >> 8) & 0xff) / 255.0f;
  state.reverse = pattern == 1;
  state.value[PARAM_DELAY_MIX] = 0.5f;
  state.value[PARAM_REVERB_MIX] = 0.5f;
  state.value[PARAM_CHORUS_MIX] = heavy ? 0.5f : 0.0f;
  state.value[PARAM_CHORUS_MODE] = heavy ? 3.5f / 4.0f : 0.5f / 4.0f;
  state.value[PARAM_DELAY_WOW] = heavy ? 0.8f : 0.0f;
  state.value[PARAM_TAPE] = heavy ? 0.5f : 0.0f;
  state.value[PARAM_MASTER_FILTER] = heavy ? 0.3f : 0.5f;
  state.freeze = (extra & 1) != 0;
  for (int i = 0; i < 4; ++i) state.slot_drone[i] = !hammer;
  for (int b = 0; b < blocks; ++b) {
    raw.trigger_gate = hammer && (b & 1) == 0;
    if (alternate) {
      state.slot_value[engine][PARAM_TIMBRE] = ((b & 1) ? timbre + 8 : timbre) / 255.0f;
    }
    controls.Process(raw, processor.max_delay());
    processor.Process(controls.params(), config, in, out, kBlockSize);
  }
}

extern "C" void bench_controls_only(int blocks) {
  for (int b = 0; b < blocks; ++b) {
    controls.Process(raw, processor.max_delay());
  }
}

int main() { return 0; }
