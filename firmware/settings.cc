// Poly-4 — flash persistence (MIT License). Hardware only.

#include "poly4/settings.h"

#include <cstring>

#include "stmlib/system/storage.h"

namespace poly4 {

stmlib::Storage<1> stock_storage;     // 0x08004000, 16 KB, stock record
stmlib::Storage<11> poly4_storage;    // 0x080E0000, 128 KB

void Settings::Init(const Config& config) {
  // Sector 1: reuse the stock / Parasites calibration. Never written here,
  // even when it is missing (only a successful calibration writes it).
  calibration_found_ = stock_storage.ParsimoniousLoad(&stock_, &stock_token_);
  if (!calibration_found_) {
    memset(&stock_, 0, sizeof(stock_));
    DefaultCalibration(&stock_.calibration);
  }

  DefaultPanelState(config, &state_);
  chord_cv_.calibrated = false;
  chord_cv_.zero_volt_adc = stock_.calibration.offset[clouds::ADC_SIZE_CV];
  chord_cv_.gain = kDefaultCvGain;
  defaults_id_ = config.defaults_id;
  if (poly4_storage.ParsimoniousLoad(&persistent_, &persistent_token_)) {
    if (LoadPanelState(config, persistent_, &state_, &chord_cv_) ==
        LOAD_INVALID) {
      // An older record layout (or garbage): defaults, and the next save
      // erases the sector instead of writing next to foreign data.
      chord_cv_.calibrated = false;
      chord_cv_.zero_volt_adc = stock_.calibration.offset[clouds::ADC_SIZE_CV];
      chord_cv_.gain = kDefaultCvGain;
      persistent_token_ = 0;
    }
    // LOAD_NEW_DEFAULTS: a setup flashed with "start from these values". The
    // old record stays until the next save, which carries the new id.
  }
}

void Settings::SaveState() {
  PackPersistent(state_, chord_cv_, defaults_id_, &persistent_);
  poly4_storage.ParsimoniousSave(persistent_, &persistent_token_);
}

void Settings::SaveCalibration() {
  stock_storage.ParsimoniousSave(stock_, &stock_token_);
  calibration_found_ = true;
  SaveState();
}

}  // namespace poly4
