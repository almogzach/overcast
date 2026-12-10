// Poly-4 — flash persistence (MIT License). Hardware only.

#ifndef POLY4_SETTINGS_H_
#define POLY4_SETTINGS_H_

#include "stmlib/stmlib.h"

#include "poly4/persistent.h"

namespace poly4 {

class Settings {
 public:
  Settings() { }
  ~Settings() { }

  void Init(const Config& config);

  // Sector 1 (stock layout) + sector 11.
  void SaveCalibration();
  // Sector 11 only.
  void SaveState();

  inline CalibrationData* mutable_calibration() { return &stock_.calibration; }
  inline ChordCvCalibration* mutable_chord_cv() { return &chord_cv_; }
  inline PanelState* mutable_state() { return &state_; }
  inline bool calibration_found() const { return calibration_found_; }

 private:
  StockSettingsData stock_;
  uint16_t stock_token_;
  Poly4Persistent persistent_;
  uint16_t persistent_token_;
  PanelState state_;
  ChordCvCalibration chord_cv_;
  bool calibration_found_;
  uint16_t defaults_id_;

  DISALLOW_COPY_AND_ASSIGN(Settings);
};

}  // namespace poly4

#endif  // POLY4_SETTINGS_H_
