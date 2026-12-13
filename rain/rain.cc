// Rain (working name) — generative firmware for Mutable Instruments Clouds
// (original 18HP hardware). MIT License. Built on the Clouds drivers and
// stmlib by Emilie Gillet, and on Overcast's engines and effects.

#include <stm32f4xx_conf.h>

#include "stmlib/system/system_clock.h"

#include "clouds/drivers/adc.h"
#include "clouds/drivers/codec.h"
#include "clouds/drivers/gate_input.h"
#include "clouds/drivers/leds.h"
#include "clouds/drivers/switches.h"
#include "clouds/drivers/system.h"
#include "clouds/drivers/version.h"

#include "poly4/config.h"
#include "rain/controls.h"
#include "rain/dsp/rain_processor.h"
#include "rain/generator.h"
#include "rain/settings.h"
#include "rain/ui.h"

using namespace stmlib;

extern "C" const uint32_t g_pfnVectors[];  // startup_stm32f4xx.s

// Hardware.
clouds::Codec codec;
clouds::Adc adc;
clouds::GateInput gate_input;
clouds::Leds leds;
clouds::Switches switches;

// Firmware.
rain::Processor processor;
rain::Generator generator;
rain::Controls controls;
rain::Ui ui;
rain::Settings settings;
float output_level;

// Memory: the delay line and the lanes' ensemble buffers in main SRAM,
// the reverb and chorus in CCM. No malloc.
const size_t kDelayBufferSize = 32000 * 3;  // 1.0 s of 12-bit float stereo
uint8_t delay_buffer[kDelayBufferSize];
float lane_buffers[rain::kNumLanes * rain::kLaneBufferSize];
int16_t reverb_buffer[poly4::kPlateBufferSize] __attribute__((section(".ccmdata")));
int16_t predelay_buffer[poly4::kPredelaySize] __attribute__((section(".ccmdata")));
float chorus_buffer[2 * poly4::kChorusBufferSize] __attribute__((section(".ccmdata")));

volatile float cpu_load = 0.0f;
volatile uint32_t note_at[rain::kNumLanes];

extern "C" uint32_t _sidata, _sdata, _edata;
const uint32_t kApplicationBase = 0x08008000;

int __errno;

extern "C" {

void NMI_Handler() { }
void HardFault_Handler() { while (1); }
void MemManage_Handler() { while (1); }
void BusFault_Handler() { while (1); }
void UsageFault_Handler() { while (1); }
void SVC_Handler() { }
void DebugMon_Handler() { }
void PendSV_Handler() { }

void SysTick_Handler() {
  system_clock.Tick();
  switches.Debounce();
  uint32_t now = system_clock.milliseconds();
  bool pressed[rain::SWITCH_LAST] = {
    switches.pressed(rain::SWITCH_MODE),
    switches.pressed(rain::SWITCH_LOAD),
    switches.pressed(rain::SWITCH_FREEZE),
  };
  ui.Tick(now, pressed);
  rain::LedFrame frame;
  uint32_t notes[rain::kNumLanes];
  for (int l = 0; l < rain::kNumLanes; ++l) notes[l] = note_at[l];
  ui.Paint(now, notes, cpu_load, &frame);
  for (int i = 0; i < 4; ++i) {
    leds.set_status(i, frame.red[i], frame.green[i]);
  }
  leds.set_freeze(frame.freeze);
  leds.Write();
}

}  // extern "C"

void FillBuffer(clouds::Codec::Frame* input, clouds::Codec::Frame* output,
                size_t n) {
  uint32_t start = DWT->CYCCNT;

  rain::RawInputs raw;
  for (int i = 0; i < clouds::ADC_CHANNEL_LAST; ++i) {
    raw.adc[i] = adc.float_value(i);
  }
  gate_input.Read();
  raw.freeze_gate = gate_input.freeze();
  raw.trigger_gate = gate_input.trigger();
  controls.Process(raw);
  adc.Convert();

  rain::NoteEvent events[rain::kNumLanes];
  generator.Process(controls.generator_params(), events);
  uint32_t now = system_clock.milliseconds();
  for (int l = 0; l < rain::kNumLanes; ++l) {
    if (events[l].on) {
      processor.NoteOn(l, events[l]);
      note_at[l] = now;
    }
  }
  controls.set_external_clock(generator.external());
  controls.SetDelayTime(generator.tick_ms(), processor.max_delay());

  processor.Process(
      controls.processor_params(),
      reinterpret_cast<const rain::ShortFrame*>(input),
      reinterpret_cast<rain::ShortFrame*>(output), n, output_level);

  // CPU load of this block: the governor sheds a lane past 85%; the meter
  // shows the peak (decaying).
  float load = static_cast<float>(DWT->CYCCNT - start) /
      (static_cast<float>(F_CPU) * static_cast<float>(n) / 32000.0f);
  processor.set_load(load);
  float l = cpu_load * 0.999f;
  cpu_load = load > l ? load : l;
}

void Init() {
  clouds::System sys;
  clouds::Version version;

  SCB->VTOR = reinterpret_cast<uint32_t>(g_pfnVectors);
  version.Init();

  // Flush denormals to zero + default NaN.
  __set_FPSCR(__get_FPSCR() | (1 << 24) | (1 << 25));

  CoreDebug->DEMCR |= CoreDebug_DEMCR_TRCENA_Msk;
  DWT->CYCCNT = 0;
  DWT->CTRL |= DWT_CTRL_CYCCNTENA_Msk;

  switches.Init();
  leds.Init();
  bool load_held = switches.pressed_immediate(rain::SWITCH_LOAD);
  bool mode_held = switches.pressed_immediate(rain::SWITCH_MODE);

  uint32_t image_end = reinterpret_cast<uint32_t>(&_sidata) +
      (reinterpret_cast<uint32_t>(&_edata) - reinterpret_cast<uint32_t>(&_sdata));
  image_end = (image_end + 3) & ~3u;
  bool image_ok = poly4::VerifyImage(
      reinterpret_cast<const uint8_t*>(kApplicationBase),
      reinterpret_cast<const poly4::ImageFooter*>(image_end));

  const poly4::Config& config = poly4::GetConfig();
  output_level = static_cast<float>(config.output_level) / 255.0f;
  poly4::InitDxBanks(reinterpret_cast<const uint8_t*>(kApplicationBase));
  settings.Init();
  rain::BootStatus boot = rain::BOOT_OK;
  if (!image_ok) {
    boot = rain::BOOT_IMAGE_ERROR;
  } else if (!settings.calibration_found()) {
    boot = rain::BOOT_DEFAULTS;
  }
  processor.Init(delay_buffer, kDelayBufferSize, reverb_buffer,
                 predelay_buffer, chorus_buffer, lane_buffers);
  generator.Init();
  adc.Init();
  gate_input.Init();
  controls.Init(settings.mutable_calibration(), settings.mutable_state(),
                config.root_at_noon);
  ui.Init(settings.mutable_state(), &controls, config.led_brightness,
          load_held, mode_held, boot, 0);

  if (!codec.Init(!version.revised(), 32000)) {
    ui.Panic(0);
  }
  if (!codec.Start(32, &FillBuffer)) {
    ui.Panic(0);
  }
  sys.StartTimers();
}

int main(void) {
  Init();
  while (1) {
    rain::UiRequest request = ui.TakeRequest();
    if (request != rain::UI_REQUEST_NONE) {
      processor.set_mute(true);
      system_clock.Delay(10);
      if (request == rain::UI_REQUEST_SAVE_CALIBRATION) {
        settings.SaveCalibration();
      } else {
        settings.SaveState();
      }
      processor.set_mute(false);
    }
  }
}
