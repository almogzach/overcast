// Rain — buttons and LEDs (MIT License).

#include "rain/ui.h"

#include <cstring>

namespace rain {

void Ui::Init(State* state, Controls* controls, uint8_t brightness,
              bool load_held_at_boot, bool mode_held_at_boot,
              BootStatus boot, uint32_t now) {
  state_ = state;
  controls_ = controls;
  brightness_ = brightness;
  request_ = UI_REQUEST_NONE;
  for (int i = 0; i < SWITCH_LAST; ++i) {
    was_pressed_[i] = false;
    consumed_[i] = false;
    long_fired_[i] = false;
    press_time_[i] = now;
    knob_travel_at_press_[i] = 0.0f;
  }
  feedback_ = FEEDBACK_NONE;
  feedback_on_ = false;
  feedback_at_ = 0;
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

void Ui::Tick(uint32_t now, const bool* pressed) {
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
        consumed_[i] = true;  // a knob was turned: LOAD layer use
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
  bool normal = mode_ == UI_MODE_NORMAL;
  state_->load_held = normal && pressed[SWITCH_LOAD] && was_pressed_[SWITCH_LOAD];
}

void Ui::OnPress(int i, uint32_t now) {
  if (mode_ != UI_MODE_NORMAL) return;
  bool combo = (i == SWITCH_FREEZE && was_pressed_[SWITCH_LOAD]) ||
      (i == SWITCH_LOAD && was_pressed_[SWITCH_FREEZE]);
  if (combo) {
    consumed_[SWITCH_FREEZE] = consumed_[SWITCH_LOAD] = true;
    request_ = UI_REQUEST_SAVE_STATE;
    feedback_ = FEEDBACK_SAVE;
    feedback_at_ = now;
  }
}

void Ui::OnLongPress(int i, uint32_t now) {
  if (mode_ != UI_MODE_NORMAL) return;
  switch (i) {
    case SWITCH_MODE:
      state_->octave_lock = !state_->octave_lock;
      feedback_ = FEEDBACK_TOGGLE;
      feedback_on_ = state_->octave_lock;
      feedback_at_ = now;
      break;
    case SWITCH_FREEZE:
      state_->reverse = !state_->reverse;
      feedback_ = FEEDBACK_TOGGLE;
      feedback_on_ = state_->reverse;
      feedback_at_ = now;
      break;
    default:
      break;
  }
}

void Ui::OnTap(int i, uint32_t now) {
  switch (mode_) {
    case UI_MODE_NORMAL:
      switch (i) {
        case SWITCH_MODE:
          if (state_->screen == SCREEN_LANES) {
            state_->screen = SCREEN_GENERATOR;
          } else if (state_->screen == SCREEN_GENERATOR) {
            state_->screen = SCREEN_FX;
            state_->fx_page = 0;
          } else if (state_->fx_page < kNumFxPages - 1) {
            ++state_->fx_page;
          } else {
            state_->screen = SCREEN_GENERATOR;
          }
          break;
        case SWITCH_LOAD:
          if (state_->screen != SCREEN_LANES) {
            state_->screen = SCREEN_LANES;
          } else {
            state_->lane_index = (state_->lane_index + 1) % kNumLanes;
          }
          break;
        case SWITCH_FREEZE:
          state_->hold = !state_->hold;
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
      if (i == SWITCH_MODE) mode_ = UI_MODE_NORMAL;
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

// A stepped knob just moved: its step, for a moment.
bool Ui::PaintStep(uint32_t now, LedFrame* frame) const {
  int param = controls_->last_stepped_param();
  uint32_t c_now = controls_->now();
  if (param < 0 || c_now - controls_->last_stepped_at() > kStepShowTime) {
    return false;
  }
  // Only while the knob's layer is on screen.
  bool on_screen = false;
  for (int k = 0; k < kNumKnobs; ++k) {
    on_screen = on_screen || LayerParam(controls_->layer(), k) == param;
  }
  if (!on_screen) return false;
  int index = controls_->StepIndex(param);
  if (index < 0) return false;
  int group = (index >> 2) % 3;
  SetColor(frame, index & 3, group, brightness_);
  (void)now;
  return true;
}

void Ui::Paint(uint32_t now, const uint32_t* note_at, float cpu_load,
               LedFrame* frame) const {
  memset(frame, 0, sizeof(*frame));
  const uint8_t normal = brightness_;
  bool blink = (now & 127) < 64;

  switch (mode_) {
    case UI_MODE_SPLASH:
      {
        uint32_t t = now - boot_time_;
        frame->freeze = true;
        if (boot_ == BOOT_IMAGE_ERROR) {
          bool on = (t / 125) % 2 == 0;
          for (int i = 0; i < 4; ++i) SetColor(frame, i, 2, on ? 255 : 0);
        } else if (t < 600) {
          // Red rain falls: a red fill, one LED every 150 ms (Overcast's
          // fill is green).
          int lit = static_cast<int>(t / 150);
          for (int i = 0; i <= lit && i < 4; ++i) SetColor(frame, i, 2, 255);
        } else {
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

  frame->freeze = state_->hold || state_->freeze;

  if (feedback_ == FEEDBACK_SAVE && now - feedback_at_ < 1000) {
    bool on = ((now - feedback_at_) / 125) % 2 == 0;
    for (int i = 0; i < 4; ++i) SetColor(frame, i, 1, on ? 255 : 0);
    return;
  }
  if (feedback_ == FEEDBACK_TOGGLE && now - feedback_at_ < 800) {
    bool on = ((now - feedback_at_) / 200) % 2 == 0;
    for (int i = 0; i < 4; ++i) SetColor(frame, i, feedback_on_ ? 0 : 2, on ? 255 : 0);
    return;
  }
  if (PaintStep(now, frame)) return;

  switch (state_->screen) {
    case SCREEN_FX:
      if (state_->load_held && (state_->fx_page & 3) == 0) {
        // Delay sends: each lane's light, as bright as its send (dim red
        // when the lane stays out of the delay).
        for (int l = 0; l < kNumLanes; ++l) {
          float send = state_->global[G_DELAY_SEND_1 + l];
          if (send > 0.02f) {
            SetColor(frame, l, 0, static_cast<uint8_t>(
                static_cast<float>(normal) * (0.15f + 0.85f * send)));
          } else {
            SetColor(frame, l, 2, normal / 6);
          }
        }
        return;
      }
      SetColor(frame, state_->fx_page & 3, 0, normal);
      return;
    case SCREEN_GENERATOR:
      for (int l = 0; l < kNumLanes; ++l) {
        bool flash = now - note_at[l] < kNoteFlashTime;
        SetColor(frame, l, 2, flash ? normal : normal / 6);
      }
      return;
    default:
      {
        int current = state_->lane_index & 3;
        for (int l = 0; l < kNumLanes; ++l) {
          bool flash = now - note_at[l] < kNoteFlashTime;
          if (flash) {
            SetColor(frame, l, 0, normal);
          } else if (l == current) {
            SetColor(frame, l, 1, normal);
          }
        }
      }
      return;
  }
}

}  // namespace rain
