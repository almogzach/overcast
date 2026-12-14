// Poly-4 — buttons and LEDs (MIT License).
//
// Pure logic: fed with debounced switch states every millisecond, produces an
// LED frame. The hardware glue (poly4.cc) moves the frame to the 74HC595.
//
//  LOAD tap            green -> orange screens, then next engine slot
//  LOAD held + knob    envelope layer (table, drift, attack, release, env)
//  MODE tap            orange -> green screens, then next FX page
//  MODE hold 1.5 s     octave lock on/off
//  FREEZE tap          reverse delay on/off
//  FREEZE hold 1 s     drone <-> triggered (current slot)
//  FREEZE + LOAD       save everything (all four slots)
//  power-on + LOAD     V/OCT calibration (C1, then C3)
//  power-on + MODE     diagnostics (CPU load meter)
//
// Turning a knob while LOAD or MODE is held cancels that button's tap and
// hold actions.
//
// LEDs: one steady light per screen (orange = engine slot, green = FX
// page). On orange screens a second, green light shows the chord (its LED =
// chord 1-4 of the group; steady for 1-4, slow blink 5-8, fast blink 9-12).
// Knobs take over relatively from where they are (no jumps, no blink).

#ifndef POLY4_UI_LOGIC_H_
#define POLY4_UI_LOGIC_H_

#include "stmlib/stmlib.h"

#include "poly4/config.h"
#include "poly4/controls.h"

namespace poly4 {

enum UiMode {
  UI_MODE_SPLASH,
  UI_MODE_NORMAL,
  UI_MODE_CALIBRATION_1,
  UI_MODE_CALIBRATION_2,
  UI_MODE_CALIBRATION_DONE,
  UI_MODE_PANIC,
  UI_MODE_DIAGNOSTICS
};

enum SwitchId {
  SWITCH_MODE,    // PC11
  SWITCH_LOAD,    // PC10
  SWITCH_FREEZE,  // PB8
  SWITCH_LAST
};

// What the boot sequence shows (power-on, and right after a firmware update):
//  OK        green fill 1-2-3-4, then all four flash green twice
//  DEFAULTS  same fill, orange flashes: settings block or calibration not
//            found, running on safe defaults
//  IMAGE     all four blink red for 3 s: the firmware image does not match
//            its checksum (flash it again)
enum BootStatus {
  BOOT_OK,
  BOOT_DEFAULTS,
  BOOT_IMAGE_ERROR
};

enum UiRequest {
  UI_REQUEST_NONE,
  UI_REQUEST_SAVE_STATE,
  UI_REQUEST_SAVE_CALIBRATION,
  UI_REQUEST_SWITCH_FIRMWARE  // v1.1: dual boot, MODE + LOAD held 3 s
};

enum Feedback {
  FEEDBACK_NONE,
  FEEDBACK_OCTAVE_LOCK,
  FEEDBACK_DRONE,
  FEEDBACK_SAVE,
  FEEDBACK_NO_OTHER_FIRMWARE
};

struct LedFrame {
  uint8_t red[4];
  uint8_t green[4];
  bool freeze;
};

const uint32_t kFreezeHold = 1000;
const uint32_t kLongHold = 1500;
const uint32_t kIndicatorTime = 1500;
const uint32_t kStepDisplayTime = 1200;
const uint32_t kStepFlashTime = 90;
const uint32_t kSplashTime = 1100;
const uint32_t kImageErrorTime = 3000;
const uint32_t kTableShowTime = 1200;
const float kShiftTravel = 0.02f;  // knob travel that counts as "turned"
const uint32_t kSwitchHold = 3000;      // MODE + LOAD: start the other firmware
const uint32_t kSwitchShowDelay = 300;  // before the lights start filling

class UiLogic {
 public:
  UiLogic() { }
  ~UiLogic() { }

  void Init(PanelState* state, Controls* controls, const Config* config,
            bool load_held_at_boot, bool mode_held_at_boot, BootStatus boot,
            uint32_t now);
  void Tick(uint32_t now, const bool* pressed);
  void Paint(uint32_t now, float peak, float cpu_load, LedFrame* frame) const;

  inline UiRequest TakeRequest() {
    UiRequest r = request_;
    request_ = UI_REQUEST_NONE;
    return r;
  }
  inline UiMode mode() const { return mode_; }
  // Dual boot: whether the other firmware is there, and its colour group
  // (0 green, 1 orange, 2 red) for the MODE + LOAD fill.
  inline void set_other_firmware(bool present, int group) {
    other_firmware_ = present;
    other_group_ = group;
  }
  inline void Panic(uint32_t now) {
    mode_ = UI_MODE_PANIC;
    mode_until_ = now + 2000;
  }

 private:
  void OnPress(int i, uint32_t now);
  void OnLongPress(int i, uint32_t now);
  void OnTap(int i, uint32_t now);

  PanelState* state_;
  Controls* controls_;
  const Config* config_;
  UiMode mode_;
  uint32_t mode_until_;
  uint32_t boot_time_;
  BootStatus boot_;
  UiRequest request_;

  bool was_pressed_[SWITCH_LAST];
  bool consumed_[SWITCH_LAST];
  bool long_fired_[SWITCH_LAST];
  uint32_t press_time_[SWITCH_LAST];
  float knob_travel_at_press_[SWITCH_LAST];


  Feedback feedback_;
  bool feedback_on_;
  uint32_t feedback_at_;

  bool switch_combo_;      // MODE + LOAD held together
  uint32_t switch_combo_at_;
  bool switching_;         // the other firmware is about to start
  bool other_firmware_;
  int other_group_;

  DISALLOW_COPY_AND_ASSIGN(UiLogic);
};

}  // namespace poly4

#endif  // POLY4_UI_LOGIC_H_
