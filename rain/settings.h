// Rain — flash persistence (MIT License). Hardware only.
//
// Sector 1: the stock Clouds settings record (calibration), shared with the
// stock firmware, Parasites and Overcast; only calibration writes it.
// Sector 11: Rain's saved panel state (its own record magic).

#ifndef RAIN_SETTINGS_H_
#define RAIN_SETTINGS_H_

#include "stmlib/stmlib.h"

#include "rain/controls.h"
#include "rain/state.h"

namespace rain {

struct StockSettingsData {
  CalibrationData calibration;
  uint8_t stock_state[8];
  uint8_t padding[8];
};
static_assert(sizeof(StockSettingsData) == 64, "must match stock Clouds");

class Settings {
 public:
  Settings() { }
  ~Settings() { }

  void Init();
  void SaveCalibration();
  void SaveState();

  inline CalibrationData* mutable_calibration() { return &stock_.calibration; }
  inline State* mutable_state() { return &state_; }
  inline bool calibration_found() const { return calibration_found_; }
  inline bool state_found() const { return state_found_; }

 private:
  StockSettingsData stock_;
  uint16_t stock_token_;
  Record record_;
  uint16_t record_token_;
  State state_;
  bool calibration_found_;
  bool state_found_;

  DISALLOW_COPY_AND_ASSIGN(Settings);
};

}  // namespace rain

#endif  // RAIN_SETTINGS_H_
