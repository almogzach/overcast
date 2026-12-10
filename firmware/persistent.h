// Poly-4 — persistent state records (MIT License).
//
// Flash sector 1 (0x08004000): the stock Clouds settings record, untouched
//   layout (calibration 48 B + stock UI state 8 B + 8 B padding). Parasites
//   uses the same record, so an existing calibration is reused as-is. Only
//   calibration writes it.
// Flash sector 11 (0x080E0000): the Poly-4 panel state, saved with
//   FREEZE + LOAD and after calibration (chord-CV calibration lives here).

#ifndef POLY4_PERSISTENT_H_
#define POLY4_PERSISTENT_H_

#include "stmlib/stmlib.h"

#include "poly4/config.h"
#include "poly4/controls.h"

namespace poly4 {

struct StockSettingsData {
  CalibrationData calibration;
  uint8_t stock_state[8];
  uint8_t padding[8];
};
static_assert(sizeof(StockSettingsData) == 64, "must match stock Clouds");

const uint8_t kPersistentMagic = 0xb7;
const uint8_t kPersistentVersion = 4;  // v4: drone per slot (slot byte 10)
const uint8_t kPersistentVersionV3 = 3;  // v0.6..v0.8 saves: still loaded
const int kSlotDroneByte = kNumSlotParams;
const int kSlotRecordSize = 12;  // bytes per slot (kNumSlotParams used)

struct Poly4Persistent {
  uint8_t magic;
  uint8_t version;
  uint8_t slot;
  uint8_t fx_page;
  uint8_t flags;              // bit 0: octave lock, 1: drone (v3; v4: the
                              // current slot's), 2: FX mode, 3: reverse delay
  uint8_t reserved_2;
  uint8_t chord_cv_calibrated;
  uint8_t reserved;
  uint8_t value[kMaxParams];  // global parameters, 0..255
  uint8_t slot_value[kNumSlots][kSlotRecordSize];  // per-slot, 0..255
  float chord_cv_zero_volt_adc;
  float chord_cv_gain;
};
static_assert(sizeof(Poly4Persistent) == 96, "record size");
static_assert(kNumSlotParams < kSlotRecordSize, "slot record too small");

inline void DefaultCalibration(CalibrationData* c) {
  c->pitch_offset = 66.67f;   // stock Clouds defaults
  c->pitch_scale = -84.26f;
  for (int i = 0; i < clouds::ADC_CHANNEL_LAST; ++i) c->offset[i] = 0.505f;
}

inline uint8_t ToByte(float v) {
  CONSTRAIN(v, 0.0f, 1.0f);
  return static_cast<uint8_t>(v * 255.0f + 0.5f);
}

inline void DefaultPanelState(const Config& config, PanelState* s) {
  for (int p = 0; p < PARAM_LAST; ++p) {
    s->value[p] = static_cast<float>(config.param_default[p]) / 255.0f;
  }
  for (int slot = 0; slot < kNumSlots; ++slot) {
    for (int p = 0; p < kNumSlotParams; ++p) {
      s->slot_value[slot][p] =
          static_cast<float>(config.slot_param[slot][p]) / 255.0f;
    }
    s->slot_drone[slot] = config.slot_drone[slot] != 0;
  }
  s->slot = 0;
  s->fx_page = 0;
  s->fx_mode = false;
  s->load_held = false;
  s->octave_lock = config.octave_lock_default != 0;
  s->reverse = false;
  s->freeze = false;
}

inline void PackPersistent(const PanelState& s, const ChordCvCalibration& cv,
                           uint16_t defaults_id, Poly4Persistent* p) {
  p->magic = kPersistentMagic;
  p->version = kPersistentVersion;
  p->slot = static_cast<uint8_t>(s.slot & 3);
  p->fx_page = static_cast<uint8_t>(s.fx_page & 3);
  p->flags = (s.octave_lock ? 1 : 0) | (SlotDrone(s) ? 2 : 0) |
      (s.fx_mode ? 4 : 0) | (s.reverse ? 8 : 0);
  // The config's defaults id, split over the two spare bytes (0 in saves
  // made before v0.8).
  p->reserved_2 = static_cast<uint8_t>(defaults_id & 0xff);
  p->chord_cv_calibrated = cv.calibrated ? 1 : 0;
  p->reserved = static_cast<uint8_t>(defaults_id >> 8);
  for (int i = 0; i < kMaxParams; ++i) {
    p->value[i] = i < PARAM_LAST ? ToByte(s.value[i]) : 0;
  }
  for (int slot = 0; slot < kNumSlots; ++slot) {
    for (int i = 0; i < kSlotRecordSize; ++i) {
      p->slot_value[slot][i] =
          i < kNumSlotParams ? ToByte(s.slot_value[slot][i]) : 0;
    }
    p->slot_value[slot][kSlotDroneByte] = s.slot_drone[slot] ? 1 : 0;
  }
  p->chord_cv_zero_volt_adc = cv.zero_volt_adc;
  p->chord_cv_gain = cv.gain;
}

inline bool UnpackPersistent(const Poly4Persistent& p, PanelState* s,
                             ChordCvCalibration* cv) {
  if (p.magic != kPersistentMagic || (p.version != kPersistentVersion &&
                                       p.version != kPersistentVersionV3)) {
    return false;
  }
  s->slot = p.slot & 3;
  s->fx_page = p.fx_page & 3;
  s->octave_lock = (p.flags & 1) != 0;
  s->fx_mode = (p.flags & 4) != 0;
  s->reverse = (p.flags & 8) != 0;
  s->load_held = false;
  s->freeze = false;
  for (int i = 0; i < PARAM_LAST; ++i) {
    s->value[i] = static_cast<float>(p.value[i]) / 255.0f;
  }
  for (int slot = 0; slot < kNumSlots; ++slot) {
    for (int i = 0; i < kNumSlotParams; ++i) {
      s->slot_value[slot][i] = static_cast<float>(p.slot_value[slot][i]) / 255.0f;
    }
    // v3 saves had one drone flag for the whole module.
    s->slot_drone[slot] = p.version == kPersistentVersionV3
        ? (p.flags & 2) != 0 : p.slot_value[slot][kSlotDroneByte] != 0;
  }
  // Reject implausible chord-CV calibration data.
  if (p.chord_cv_calibrated && p.chord_cv_gain > 0.02f &&
      p.chord_cv_gain < 0.5f && p.chord_cv_zero_volt_adc > 0.0f &&
      p.chord_cv_zero_volt_adc < 1.5f) {
    cv->calibrated = true;
    cv->gain = p.chord_cv_gain;
    cv->zero_volt_adc = p.chord_cv_zero_volt_adc;
  } else {
    cv->calibrated = false;
  }
  return true;
}

inline uint16_t SavedDefaultsId(const Poly4Persistent& p) {
  return static_cast<uint16_t>(p.reserved_2 | (p.reserved << 8));
}

enum LoadResult {
  LOAD_SAVED_STATE,    // the saved panel state is in use
  LOAD_NEW_DEFAULTS,   // the config asks for its starting values: saved
                       // sounds skipped (chord-CV calibration kept)
  LOAD_INVALID         // no usable record: defaults
};

// Builds the panel state at boot from the config and the saved record.
inline LoadResult LoadPanelState(const Config& config,
                                 const Poly4Persistent& p, PanelState* s,
                                 ChordCvCalibration* cv) {
  DefaultPanelState(config, s);
  PanelState saved = *s;
  if (!UnpackPersistent(p, &saved, cv)) {
    return LOAD_INVALID;
  }
  if (config.defaults_id != 0 && SavedDefaultsId(p) != config.defaults_id) {
    return LOAD_NEW_DEFAULTS;
  }
  *s = saved;
  return LOAD_SAVED_STATE;
}

}  // namespace poly4

#endif  // POLY4_PERSISTENT_H_
