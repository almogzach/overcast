// Poly-4 — user-configurable settings block (MIT License).

#include "poly4/config.h"

#include <cstddef>
#include <cstring>

namespace poly4 {

// Built-in copy, used when the flash block is missing or corrupted.
const Config kDefaultConfig =
#include "poly4/config_default.inc"
;

// Copy at a fixed flash address, patched by finalize_bin.py (CRC) and by the
// configurator (everything).
#ifndef TEST
__attribute__((section(".poly4_config"), used))
#endif
const Config kFlashConfig =
#include "poly4/config_default.inc"
;

// Running CRC32 (zlib polynomial): start from 0, chain the calls.
uint32_t Crc32Update(uint32_t crc, const void* data, size_t size) {
  const uint8_t* p = static_cast<const uint8_t*>(data);
  crc = ~crc;
  while (size--) {
    crc ^= *p++;
    for (int i = 0; i < 8; ++i) {
      crc = (crc >> 1) ^ (0xedb88320 & (0 - (crc & 1)));
    }
  }
  return ~crc;
}

uint32_t Crc32(const void* data, size_t size) {
  return Crc32Update(0, data, size);
}

bool VerifyImage(const uint8_t* base, const ImageFooter* footer) {
  if (footer->magic != kImageMagic || footer->crc != ~footer->crc_inverse) {
    return false;
  }
  uint32_t length = footer->length;
  if (length < kConfigOffset + sizeof(Config) || length > 480 * 1024 ||
      reinterpret_cast<const uint8_t*>(footer) != base + length) {
    return false;
  }
  uint32_t crc = Crc32Update(0, base, kConfigOffset);
  uint32_t after = kConfigOffset + sizeof(Config);
  crc = Crc32Update(crc, base + after, length - after);
  return crc == footer->crc;
}

bool ConfigIsValid(const Config& c) {
  if (c.magic != kConfigMagic || c.version != kConfigVersion ||
      c.size != sizeof(Config)) {
    return false;
  }
  if (Crc32(&c, offsetof(Config, crc)) != c.crc) {
    return false;
  }
  // Sanity checks on every index the firmware dereferences.
  for (int i = 0; i < kNumSlots; ++i) {
    if (c.slot_engine[i] >= ENGINE_LAST) return false;
  }
  for (int l = 0; l < LAYER_LAST; ++l) {
    for (int k = 0; k < kNumLayeredKnobs; ++k) {
      uint8_t p = c.layer_map[l][k];
      if (p >= PARAM_LAST && p != kParamNone) return false;
    }
  }
  for (int i = 0; i < 3; ++i) {
    if (c.cv_map[i] >= PARAM_LAST && c.cv_map[i] != kParamNone) return false;
  }
  for (int i = 0; i < kNumNoteValues; ++i) {
    if (c.note_value_milli[i] == 0) return false;
  }
  return c.clock_ppqn >= 1 && c.clock_ppqn <= 96 &&
      c.root_at_noon >= 12 && c.root_at_noon <= 60;
}

bool ConfigFromFlashIsValid() {
  return ConfigIsValid(kFlashConfig);
}

const Config& GetConfig() {
  static const Config* config = NULL;
  if (!config) {
    config = ConfigIsValid(kFlashConfig) ? &kFlashConfig : &kDefaultConfig;
  }
  return *config;
}

}  // namespace poly4
