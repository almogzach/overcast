// Rain — flash persistence (MIT License). Hardware only.

#include "rain/settings.h"

#include <cstring>

#include "stmlib/system/storage.h"

namespace rain {

stmlib::Storage<1> stock_storage;     // 0x08004000, 16 KB, stock record
stmlib::Storage<11> rain_storage;     // 0x080E0000, 128 KB

void Settings::Init() {
  calibration_found_ = stock_storage.ParsimoniousLoad(&stock_, &stock_token_);
  if (!calibration_found_) {
    memset(&stock_, 0, sizeof(stock_));
    stock_.calibration.pitch_offset = 66.67f;   // stock Clouds defaults
    stock_.calibration.pitch_scale = -84.26f;
    for (int i = 0; i < clouds::ADC_CHANNEL_LAST; ++i) {
      stock_.calibration.offset[i] = 0.505f;
    }
  }
  DefaultState(&state_);
  state_found_ = rain_storage.ParsimoniousLoad(&record_, &record_token_) &&
      UnpackRecord(record_, &state_);
  if (!state_found_) {
    // Overcast's record, an older one or nothing: factory sound, and the
    // next save erases the sector instead of writing next to foreign data.
    DefaultState(&state_);
    record_token_ = 0;
  }
}

void Settings::SaveState() {
  PackRecord(state_, &record_);
  rain_storage.ParsimoniousSave(record_, &record_token_);
}

void Settings::SaveCalibration() {
  stock_storage.ParsimoniousSave(stock_, &stock_token_);
  calibration_found_ = true;
}

}  // namespace rain
