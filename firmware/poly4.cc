// Poly-4 — 4-voice chord synthesizer firmware for Mutable Instruments Clouds
// (original 18HP hardware). MIT License. Built on the Clouds drivers and
// stmlib by Emilie Gillet.

#include <stm32f4xx_conf.h>

#include "stmlib/system/system_clock.h"

#include "clouds/drivers/adc.h"
#include "clouds/drivers/codec.h"
#include "clouds/drivers/gate_input.h"
#include "clouds/drivers/leds.h"
#include "clouds/drivers/switches.h"
#include "clouds/drivers/system.h"
#include "clouds/drivers/version.h"

#include "poly4/boot_select.h"
#include "poly4/config.h"
#include "poly4/controls.h"
#include "poly4/dsp/processor.h"
#include "poly4/settings.h"
#include "poly4/ui_logic.h"

using namespace stmlib;

extern "C" const uint32_t g_pfnVectors[];  // startup_stm32f4xx.s

// Hardware.
clouds::Codec codec;
clouds::Adc adc;
clouds::GateInput gate_input;
clouds::Leds leds;
clouds::Switches switches;

// Firmware.
poly4::Processor processor;
poly4::Controls controls;
poly4::UiLogic ui;
poly4::Settings settings;
const poly4::Config* config;

// Memory: delay line in main SRAM, everything else in CCM. No malloc.
const size_t kDelayBufferSize = 38912 * 3;  // 1.216 s of 12-bit float stereo
uint8_t delay_buffer[kDelayBufferSize];
int16_t reverb_buffer[poly4::kPlateBufferSize] __attribute__((section(".ccmdata")));
int16_t predelay_buffer[poly4::kPredelaySize] __attribute__((section(".ccmdata")));
float ensemble_buffer[poly4::kEnsembleBufferSize] __attribute__((section(".ccmdata")));
float rotary_buffer[poly4::kRotaryBufferSize] __attribute__((section(".ccmdata")));
float chorus_buffer[2 * poly4::kChorusBufferSize] __attribute__((section(".ccmdata")));

volatile float cpu_load = 0.0f;

// Linker symbols: the image ends with the .data load image.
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
  bool pressed[poly4::SWITCH_LAST] = {
    switches.pressed(poly4::SWITCH_MODE),
    switches.pressed(poly4::SWITCH_LOAD),
    switches.pressed(poly4::SWITCH_FREEZE),
  };
  ui.Tick(now, pressed);
  poly4::LedFrame frame;
  ui.Paint(now, processor.peak(), cpu_load, &frame);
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

  poly4::RawInputs raw;
  for (int i = 0; i < clouds::ADC_CHANNEL_LAST; ++i) {
    raw.adc[i] = adc.float_value(i);
  }
  gate_input.Read();
  raw.freeze_gate = gate_input.freeze();
  raw.trigger_gate = gate_input.trigger();
  controls.Process(raw, processor.max_delay());
  adc.Convert();

  processor.Process(
      controls.params(), *config,
      reinterpret_cast<const poly4::ShortFrame*>(input),
      reinterpret_cast<poly4::ShortFrame*>(output), n);

  // CPU load: cycles used / cycles available for this block (peak, decaying).
  float load = static_cast<float>(DWT->CYCCNT - start) /
      (static_cast<float>(F_CPU) * static_cast<float>(n) / 32000.0f);
  float l = cpu_load * 0.999f;
  cpu_load = load > l ? load : l;
}

void Init() {
  clouds::System sys;
  clouds::Version version;

  // The real vector table sits at the start of sector 3 (the boot stub in
  // sector 2 has already pointed VTOR there; this is the same value).
  SCB->VTOR = reinterpret_cast<uint32_t>(g_pfnVectors);
  version.Init();

  // Flush denormals to zero + default NaN: decaying filters and feedback
  // loops never fall into slow subnormal arithmetic.
  __set_FPSCR(__get_FPSCR() | (1 << 24) | (1 << 25));

  // Cycle counter for the CPU meter.
  CoreDebug->DEMCR |= CoreDebug_DEMCR_TRCENA_Msk;
  DWT->CYCCNT = 0;
  DWT->CTRL |= DWT_CTRL_CYCCNTENA_Msk;

  switches.Init();
  leds.Init();
  bool load_held = switches.pressed_immediate(poly4::SWITCH_LOAD);
  bool mode_held = switches.pressed_immediate(poly4::SWITCH_MODE);

  // Firmware image check against the footer stamped by finalize_bin.py.
  uint32_t image_end = reinterpret_cast<uint32_t>(&_sidata) +
      (reinterpret_cast<uint32_t>(&_edata) - reinterpret_cast<uint32_t>(&_sdata));
  image_end = (image_end + 3) & ~3u;
  bool image_ok = poly4::VerifyImage(
      reinterpret_cast<const uint8_t*>(kApplicationBase),
      reinterpret_cast<const poly4::ImageFooter*>(image_end));

  config = &poly4::GetConfig();
  poly4::InitDxBanks(reinterpret_cast<const uint8_t*>(kApplicationBase));
  settings.Init(*config);
  poly4::BootStatus boot = poly4::BOOT_OK;
  if (!image_ok) {
    boot = poly4::BOOT_IMAGE_ERROR;
  } else if (!poly4::ConfigFromFlashIsValid() || !settings.calibration_found()) {
    boot = poly4::BOOT_DEFAULTS;
  }
  processor.Init(delay_buffer, kDelayBufferSize, reverb_buffer,
                 predelay_buffer, ensemble_buffer, rotary_buffer,
                 chorus_buffer);
  adc.Init();
  gate_input.Init();
  controls.Init(config, settings.mutable_calibration(),
                settings.mutable_chord_cv(), settings.mutable_state());
  ui.Init(settings.mutable_state(), &controls, config, load_held, mode_held,
          boot, 0);

  // Dual boot (v1.1): if MODE + LOAD at power-on picked this firmware, make
  // the choice stick; tell the UI whether Rain is there to switch to.
  poly4::RecordOwnBootSlot();
  ui.set_other_firmware(
      poly4::BootSlotValid(poly4::OtherBootSlot(poly4::OwnBootSlot())), 2);

  // Codec master/slave depends on the hardware revision (as in stock Clouds).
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
    poly4::UiRequest request = ui.TakeRequest();
    if (request != poly4::UI_REQUEST_NONE) {
      // Mute (4 ms ramp) so that the DMA keeps replaying silence while flash
      // erase/program stalls the CPU, then write, then unmute.
      processor.set_mute(true);
      system_clock.Delay(10);
      if (request == poly4::UI_REQUEST_SWITCH_FIRMWARE) {
        // Show the other firmware's colour for a moment, then restart into
        // it (only returns if it is gone).
        system_clock.Delay(300);
        poly4::SwitchToOtherFirmware();
      } else if (request == poly4::UI_REQUEST_SAVE_CALIBRATION) {
        settings.SaveCalibration();
      } else {
        settings.SaveState();
      }
      processor.set_mute(false);
    }
  }
}
