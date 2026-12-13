// Rain — buttons and LEDs (MIT License). Pure logic, as Overcast's UiLogic.
//
//  LOAD tap             back to the lanes (orange), then next lane
//  LOAD held + knob     lane: rate, register, attack, release, sound
//                       generator: tempo, dynamics, gate, scatter, filter env
//                       delay page: delay send of lanes 1-4, audio input
//  MODE tap             lanes -> generator (red) -> FX pages 1-4 (green)
//                       -> generator ...
//  MODE hold 1.5 s      PITCH in octaves on/off
//  FREEZE tap           hold the loop (locked whatever LOCK says) on/off
//  FREEZE hold 1 s      reverse delay on/off
//  FREEZE + LOAD        save everything
//  power-on + LOAD      V/OCT calibration (C1, then C3)
//  power-on + MODE      CPU load meter
//
// LEDs: orange screens show the lane (steady orange); each lane's LED
// flashes green on its notes. The red screen glows dim red, each LED
// flashing red on its lane's notes. Green screens: one green light per page;
// LOAD held on the delay page shows the delay sends (green = in the delay,
// brighter = more; dim red = out of it).
// A stepped knob (scale, length, rate, register, sound, delay note, chorus
// mode, tempo ratio) shows its step for a moment: LED = step 1-4 of the
// group, green for 1-4, orange 5-8, red 9-12. FREEZE LED: the loop is held,
// or the FREEZE jack holds the effects.

#ifndef RAIN_UI_H_
#define RAIN_UI_H_

#include "stmlib/stmlib.h"

#include "rain/controls.h"
#include "rain/state.h"

namespace rain {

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
  SWITCH_MODE,
  SWITCH_LOAD,
  SWITCH_FREEZE,
  SWITCH_LAST
};

enum BootStatus {
  BOOT_OK,
  BOOT_DEFAULTS,
  BOOT_IMAGE_ERROR
};

enum UiRequest {
  UI_REQUEST_NONE,
  UI_REQUEST_SAVE_STATE,
  UI_REQUEST_SAVE_CALIBRATION
};

enum Feedback {
  FEEDBACK_NONE,
  FEEDBACK_TOGGLE,
  FEEDBACK_SAVE
};

struct LedFrame {
  uint8_t red[4];
  uint8_t green[4];
  bool freeze;
};

const uint32_t kFreezeHold = 1000;
const uint32_t kLongHold = 1500;
const uint32_t kStepShowTime = 1200;
const uint32_t kSplashTime = 1100;
const uint32_t kImageErrorTime = 3000;
const uint32_t kNoteFlashTime = 70;
const float kShiftTravel = 0.02f;

class Ui {
 public:
  Ui() { }
  ~Ui() { }

  void Init(State* state, Controls* controls, uint8_t brightness,
            bool load_held_at_boot, bool mode_held_at_boot, BootStatus boot,
            uint32_t now);
  void Tick(uint32_t now, const bool* pressed);
  // note_at: per lane, the time (ms) of its last note.
  void Paint(uint32_t now, const uint32_t* note_at, float cpu_load,
             LedFrame* frame) const;

  inline UiRequest TakeRequest() {
    UiRequest r = request_;
    request_ = UI_REQUEST_NONE;
    return r;
  }
  inline UiMode mode() const { return mode_; }
  inline void Panic(uint32_t now) {
    mode_ = UI_MODE_PANIC;
    mode_until_ = now + 2000;
  }

 private:
  void OnPress(int i, uint32_t now);
  void OnLongPress(int i, uint32_t now);
  void OnTap(int i, uint32_t now);
  bool PaintStep(uint32_t now, LedFrame* frame) const;

  State* state_;
  Controls* controls_;
  uint8_t brightness_;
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

  DISALLOW_COPY_AND_ASSIGN(Ui);
};

}  // namespace rain

#endif  // RAIN_UI_H_
