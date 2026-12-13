// Rain — ARM benchmark image (runs in an emulator, see cpu_estimate.py).
// Same sources and compiler flags as the firmware, without the drivers.

#include <cstring>

#include "rain/controls.h"
#include "rain/dsp/rain_processor.h"
#include "rain/generator.h"
#include "rain/state.h"

using namespace rain;

extern "C" {
extern uint32_t _sidata, _sdata, _edata, _sbss, _ebss;
void __libc_init_array();
}

static uint8_t delay_buffer[32000 * 3];
static int16_t reverb_buffer[poly4::kPlateBufferSize] __attribute__((section(".ccmdata")));
static int16_t predelay_buffer[poly4::kPredelaySize] __attribute__((section(".ccmdata")));
static float chorus_buffer[2 * poly4::kChorusBufferSize] __attribute__((section(".ccmdata")));
static float lane_buffers[kNumLanes * kLaneBufferSize];

static Processor processor;
static Generator generator;
static Controls controls;
static State state;
static CalibrationData calibration;
static ShortFrame in[kBlockSize];
static ShortFrame out[kBlockSize];
static RawInputs raw;
static uint32_t block_count;

int __errno;
extern "C" void _init() { }

extern "C" void bench_init() {
  uint32_t* src = &_sidata;
  for (uint32_t* dst = &_sdata; dst < &_edata; ) *dst++ = *src++;
  for (uint32_t* dst = &_sbss; dst < &_ebss; ) *dst++ = 0;
  __libc_init_array();
  DefaultState(&state);
  calibration.pitch_offset = 66.67f;
  calibration.pitch_scale = -84.26f;
  for (int i = 0; i < clouds::ADC_CHANNEL_LAST; ++i) calibration.offset[i] = 0.505f;
  processor.Init(delay_buffer, sizeof(delay_buffer), reverb_buffer,
                 predelay_buffer, chorus_buffer, lane_buffers);
  generator.Init();
  controls.Init(&calibration, &state);
  for (int i = 0; i < clouds::ADC_CHANNEL_LAST; ++i) raw.adc[i] = 0.5f;
  raw.freeze_gate = raw.trigger_gate = false;
  block_count = 0;
}

// sound: Sound for every lane (12 = the factory lanes); every: a new note on
// every lane each `every` blocks (both voices of every lane keep sounding);
// timbre: 0..255; extra: bits 0..7 character, bit 8 heavy FX (ensemble
// chorus, wow, tape, DJ filter, reverse delay), bit 9 = generator only
// (no forced notes: the generator plays the factory patterns, densities up).
extern "C" void bench_run(int sound, int every, int timbre, int blocks,
                          int extra) {
  float character = static_cast<float>(extra & 255) / 255.0f;
  bool heavy = (extra >> 8) & 1;
  bool generator_only = (extra >> 9) & 1;
  // Every scenario starts from the factory globals (effects as shipped).
  State defaults;
  DefaultState(&defaults);
  for (int g = 0; g < G_LAST; ++g) state.global[g] = defaults.global[g];
  for (int l = 0; l < kNumLanes; ++l) {
    if (sound < SOUND_LAST) {
      state.lane[l][LANE_SOUND] = StepValue(sound, SOUND_LAST);
      state.lane[l][LANE_TIMBRE] = static_cast<float>(timbre) / 255.0f;
      state.lane[l][LANE_CHARACTER] = character;
    }
    state.lane[l][LANE_RELEASE] = 1.0f;   // long tails: both voices sound
    state.lane[l][LANE_ATTACK] = 0.0f;
    state.lane[l][LANE_CUTOFF] = 1.0f;
    if (generator_only) {
      state.lane[l][LANE_DENSITY] = 1.0f;
      state.lane[l][LANE_RATE] = StepValue(kNumRates - 1, kNumRates);
    } else {
      state.lane[l][LANE_DENSITY] = 0.0f;  // only the forced notes
    }
  }
  state.global[G_GATE] = 1.0f;
  state.global[G_FILTER_ENV] = 1.0f;
  if (heavy) {
    state.global[G_CHORUS_MODE] = StepValue(3, 4);
    state.global[G_CHORUS_MIX] = 0.5f;
    state.global[G_DELAY_WOW] = 1.0f;
    state.global[G_TAPE] = 1.0f;
    state.global[G_MASTER_FILTER] = 0.2f;
    state.reverse = true;
  } else {
    state.reverse = false;
  }
  for (int b = 0; b < blocks; ++b) {
    controls.Process(raw);
    NoteEvent events[kNumLanes];
    generator.Process(controls.generator_params(), events);
    for (int l = 0; l < kNumLanes; ++l) {
      // every < 0: only the first -every lanes play.
      int lanes = every < 0 ? -every : kNumLanes;
      int period = every < 0 ? 20 : every;
      if (!generator_only && every != 0 && l < lanes &&
          (block_count % period) == 0) {
        events[l].on = true;
        events[l].note = 48.0f + static_cast<float>((block_count / period + l * 7) % 24);
        events[l].velocity = 1.0f;
        events[l].pan = 0.0f;
        events[l].gate = 4000;
      }
      if (events[l].on) processor.NoteOn(l, events[l]);
    }
    controls.SetDelayTime(generator.tick_ms(), processor.max_delay());
    processor.Process(controls.processor_params(), in, out, kBlockSize, 0.45f);
    ++block_count;
  }
}
int main() { return 0; }
