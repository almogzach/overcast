// Poly-4 — buttons and LEDs (MIT License).

#include "poly4/ui_logic.h"

#include <cstring>

namespace poly4 {

void UiLogic::Init(PanelState* state, Controls* controls, const Config* config,
                   bool load_held_at_boot, bool mode_held_at_boot,
                   BootStatus boot, uint32_t now) {
  state_ = state;
  controls_ = controls;
  config_ = config;
  request_ = UI_REQUEST_NONE;
  for (int i = 0; i < SWITCH_LAST; ++i) {
    // Buttons held at boot are consumed until released.
    was_pressed_[i] = false;
    consumed_[i] = false;
    long_fired_[i] = false;
    press_time_[i] = now;
    knob_travel_at_press_[i] = 0.0f;
  }
  feedback_ = FEEDBACK_NONE;
  feedback_on_ = false;
  feedback_at_ = 0;
  switch_combo_ = false;
  switch_combo_at_ = now;
  switching_ = false;
  other_firmware_ = false;
  other_group_ = 2;
  if (load_held_at_boot) {
    mode_ = UI_MODE_CALIBRATION_1;
    was_pressed_[SWITCH_LOAD] = true;
    consumed_[SWITCH_LOAD] = true;
  } else if (mode_held_at_boot) {
    mode_ = UI_MODE_DIAGNOSTICS;
    was_pressed_[SWITCH_MODE] = true;
    consumed_[SWITCH_MODE] = true;
  } else {
    mode_ = UI_MODE_SPLASH;
  }
  boot_ = boot;
  boot_time_ = now;
  mode_until_ = now + (boot == BOOT_IMAGE_ERROR ? kImageErrorTime : kSplashTime);
}

void UiLogic::Tick(uint32_t now, const bool* pressed) {
  if ((mode_ == UI_MODE_SPLASH || mode_ == UI_MODE_CALIBRATION_DONE ||
       mode_ == UI_MODE_PANIC) && static_cast<int32_t>(now - mode_until_) >= 0) {
    mode_ = UI_MODE_NORMAL;
  }
  float travel = controls_->knob_travel();
  for (int i = 0; i < SWITCH_LAST; ++i) {
    if (pressed[i] && !was_pressed_[i]) {
      press_time_[i] = now;
      knob_travel_at_press_[i] = travel;
      consumed_[i] = false;
      long_fired_[i] = false;
      was_pressed_[i] = true;
      OnPress(i, now);
    } else if (pressed[i] && !consumed_[i] && !long_fired_[i]) {
      if (i != SWITCH_FREEZE && travel - knob_travel_at_press_[i] > kShiftTravel) {
        consumed_[i] = true;  // a knob was turned: shift-layer use
      } else {
        uint32_t hold = i == SWITCH_FREEZE ? kFreezeHold : kLongHold;
        if (now - press_time_[i] >= hold) {
          long_fired_[i] = true;
          OnLongPress(i, now);
        }
      }
    } else if (!pressed[i] && was_pressed_[i]) {
      was_pressed_[i] = false;
      if (i != SWITCH_FREEZE && travel - knob_travel_at_press_[i] > kShiftTravel) {
        consumed_[i] = true;
      }
      if (!consumed_[i] && !long_fired_[i]) {
        OnTap(i, now);
      }
    }
  }
  // Dual boot: MODE + LOAD held for 3 s starts the other firmware.
  if (switch_combo_) {
    if (!pressed[SWITCH_MODE] || !pressed[SWITCH_LOAD] ||
        mode_ != UI_MODE_NORMAL) {
      switch_combo_ = false;
    } else if (now - switch_combo_at_ >= kSwitchHold) {
      switch_combo_ = false;
      if (other_firmware_) {
        switching_ = true;
        request_ = UI_REQUEST_SWITCH_FIRMWARE;
      } else {
        feedback_ = FEEDBACK_NO_OTHER_FIRMWARE;
        feedback_at_ = now;
      }
    }
  }
  // Shift layers follow the buttons directly (normal mode only).
  bool normal = mode_ == UI_MODE_NORMAL;
  state_->load_held = normal && !switch_combo_ && !switching_ &&
      pressed[SWITCH_LOAD] && was_pressed_[SWITCH_LOAD];
}

void UiLogic::OnPress(int i, uint32_t now) {
  if (mode_ != UI_MODE_NORMAL) return;
  // FREEZE + LOAD (either order): save.
  bool combo = (i == SWITCH_FREEZE && was_pressed_[SWITCH_LOAD]) ||
      (i == SWITCH_LOAD && was_pressed_[SWITCH_FREEZE]);
  if (combo) {
    consumed_[SWITCH_FREEZE] = consumed_[SWITCH_LOAD] = true;
    request_ = UI_REQUEST_SAVE_STATE;
    feedback_ = FEEDBACK_SAVE;
    feedback_at_ = now;
  }
  // MODE + LOAD (either order): hold 3 s to start the other firmware. Both
  // buttons are consumed, so neither taps nor long-presses fire.
  bool switch_combo = (i == SWITCH_MODE && was_pressed_[SWITCH_LOAD]) ||
      (i == SWITCH_LOAD && was_pressed_[SWITCH_MODE]);
  if (switch_combo) {
    consumed_[SWITCH_MODE] = consumed_[SWITCH_LOAD] = true;
    switch_combo_ = true;
    switch_combo_at_ = now;
  }
}

void UiLogic::OnLongPress(int i, uint32_t now) {
  if (mode_ != UI_MODE_NORMAL) return;
  switch (i) {
    case SWITCH_MODE:
      state_->octave_lock = !state_->octave_lock;
      feedback_ = FEEDBACK_OCTAVE_LOCK;
      feedback_on_ = state_->octave_lock;
      feedback_at_ = now;
      break;
    case SWITCH_LOAD:
      break;  // the chord table is on LOAD + POSITION
    case SWITCH_FREEZE:
      // v0.9: drone / triggered is a setting of the current slot.
      state_->slot_drone[state_->slot & 3] = !SlotDrone(*state_);
      feedback_ = FEEDBACK_DRONE;
      feedback_on_ = SlotDrone(*state_);
      feedback_at_ = now;
      break;
  }
}

void UiLogic::OnTap(int i, uint32_t now) {
  switch (mode_) {
    case UI_MODE_NORMAL:
      switch (i) {
        case SWITCH_MODE:
          if (!state_->fx_mode) {
            state_->fx_mode = true;
          } else {
            state_->fx_page = (state_->fx_page + 1) % kNumFxPages;
          }
          break;
        case SWITCH_LOAD:
          if (state_->fx_mode) {
            state_->fx_mode = false;
          } else {
            state_->slot = (state_->slot + 1) % kNumSlots;
          }
          break;
        case SWITCH_FREEZE:
          state_->reverse = !state_->reverse;
          break;
      }
      break;
    case UI_MODE_CALIBRATION_1:
      if (i == SWITCH_LOAD) {
        controls_->CalibrateC1();
        mode_ = UI_MODE_CALIBRATION_2;
      }
      break;
    case UI_MODE_CALIBRATION_2:
      if (i == SWITCH_LOAD) {
        if (controls_->CalibrateC3()) {
          request_ = UI_REQUEST_SAVE_CALIBRATION;
          mode_ = UI_MODE_CALIBRATION_DONE;
          mode_until_ = now + 1000;
        } else {
          Panic(now);
        }
      }
      break;
    case UI_MODE_DIAGNOSTICS:
      if (i == SWITCH_MODE) {
        mode_ = UI_MODE_NORMAL;
      }
      break;
    default:
      break;
  }
}

static inline void SetColor(LedFrame* f, int led, int group, uint8_t level) {
  // group 0 = green, 1 = orange, 2 = red
  f->red[led] = group == 0 ? 0 : level;
  f->green[led] = group == 2 ? 0 : level;
}

void UiLogic::Paint(uint32_t now, float peak, float cpu_load,
                    LedFrame* frame) const {
  memset(frame, 0, sizeof(*frame));
  const uint8_t normal = config_->led_brightness;
  bool blink = (now & 127) < 64;  // ~8 Hz

  switch (mode_) {
    case UI_MODE_SPLASH:
      {
        uint32_t t = now - boot_time_;
        frame->freeze = true;
        if (boot_ == BOOT_IMAGE_ERROR) {
          bool on = (t / 125) % 2 == 0;
          for (int i = 0; i < 4; ++i) SetColor(frame, i, 2, on ? 255 : 0);
        } else if (t < 600) {
          // Green fill, one LED every 150 ms.
          int lit = static_cast<int>(t / 150);
          for (int i = 0; i <= lit && i < 4; ++i) SetColor(frame, i, 0, 255);
        } else {
          // Two flashes: green = all good, orange = running on defaults.
          bool on = t < 800 || (t >= 900 && t < 1100);
          int group = boot_ == BOOT_OK ? 0 : 1;
          for (int i = 0; i < 4; ++i) SetColor(frame, i, group, on ? 255 : 0);
        }
      }
      return;
    case UI_MODE_CALIBRATION_1:
      SetColor(frame, 0, 1, blink ? normal : 0);
      SetColor(frame, 1, 1, blink ? normal : 0);
      return;
    case UI_MODE_CALIBRATION_2:
      for (int i = 0; i < 4; ++i) SetColor(frame, i, 1, blink ? normal : 0);
      return;
    case UI_MODE_CALIBRATION_DONE:
      for (int i = 0; i < 4; ++i) SetColor(frame, i, 0, 255);
      return;
    case UI_MODE_PANIC:
      for (int i = 0; i < 4; ++i) SetColor(frame, i, 2, 255);
      return;
    case UI_MODE_DIAGNOSTICS:
      {
        int group = cpu_load < 0.5f ? 0 : (cpu_load < 0.75f ? 1 : 2);
        for (int i = 0; i < 4; ++i) {
          float level = (cpu_load - 0.25f * static_cast<float>(i)) * 4.0f;
          CONSTRAIN(level, 0.0f, 1.0f);
          SetColor(frame, i, group, static_cast<uint8_t>(level * 255.0f));
        }
        frame->freeze = blink;
      }
      return;
    default:
      break;
  }

  // FREEZE LED: reverse delay on, or effects frozen by the jack.
  frame->freeze = state_->reverse || state_->freeze;

  // 0. Dual boot: the lights fill in the other firmware's colour while MODE
  //    + LOAD are held (one light per 3/4 s), then stay lit while it starts.
  //    With no other firmware: two red blinks after the 3 s.
  if (switching_) {
    for (int i = 0; i < 4; ++i) SetColor(frame, i, other_group_, 255);
    frame->freeze = false;
    return;
  }
  if (switch_combo_ && other_firmware_ &&
      now - switch_combo_at_ >= kSwitchShowDelay) {
    uint32_t lit = (now - switch_combo_at_) * 4 / kSwitchHold;
    for (uint32_t i = 0; i <= lit && i < 4; ++i) {
      SetColor(frame, i, other_group_, 255);
    }
    return;
  }
  if (feedback_ == FEEDBACK_NO_OTHER_FIRMWARE && now - feedback_at_ < 800) {
    bool on = ((now - feedback_at_) / 200) % 2 == 0;
    for (int i = 0; i < 4; ++i) SetColor(frame, i, 2, on ? 255 : 0);
    return;
  }

  // 1. Save confirmation: orange x4 over 1 s.
  if (feedback_ == FEEDBACK_SAVE && now - feedback_at_ < 1000) {
    bool on = ((now - feedback_at_) / 125) % 2 == 0;
    for (int i = 0; i < 4; ++i) SetColor(frame, i, 1, on ? 255 : 0);
    return;
  }
  // 2. Octave lock / drone toggles: all green (on) or red (off), 2 blinks.
  if ((feedback_ == FEEDBACK_OCTAVE_LOCK || feedback_ == FEEDBACK_DRONE) &&
      now - feedback_at_ < 800) {
    bool on = ((now - feedback_at_) / 200) % 2 == 0;
    for (int i = 0; i < 4; ++i) SetColor(frame, i, feedback_on_ ? 0 : 2, on ? 255 : 0);
    return;
  }

  // 3. One steady light for the screen: the slot (orange) or the FX page
  //    (green).
  const uint32_t c_now = controls_->now();
  if (state_->fx_mode) {
    SetColor(frame, state_->fx_page & 3, 0, normal);
    return;
  }
  int slot_led = state_->slot & 3;

  // 4. Orange screens: a green light for the chord (or a red light for the
  //    chord table right after LOAD + POSITION moved it).
  uint32_t position_moved = controls_->knob_moved_at(KNOB_POSITION);
  int second_led;
  int second_group;
  bool second_on;
  if (state_->load_held && position_moved && c_now - position_moved < kTableShowTime) {
    second_led = controls_->params().synth.table & 3;
    second_group = 2;
    second_on = true;
  } else {
    int chord = controls_->params().synth.chord;
    CONSTRAIN(chord, 0, kNumChords - 1);
    second_led = chord & 3;
    second_group = 0;
    int group = chord >> 2;
    second_on = group == 0 ||
        (group == 1 && (now % 1000) < 500) ||
        (group == 2 && (now % 334) < 167);
  }
  if (second_led == slot_led) {
    // Shared LED: alternate orange (slot) and the chord / table colour.
    bool show_slot = (now % 1000) < 500;
    if (show_slot) {
      SetColor(frame, slot_led, 1, normal);
    } else if (second_on) {
      SetColor(frame, second_led, second_group, normal);
    }
    return;
  }
  SetColor(frame, slot_led, 1, normal);
  if (second_on) SetColor(frame, second_led, second_group, normal);
}

}  // namespace poly4
