// Poly-4 — user-configurable settings block (MIT License).

#include "poly4/config.h"
#include "poly4/dsp/dx/dx_banks.h"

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
  // The setup area (config block and user banks) is left out: the
  // configurator rewrites it.
  if (length < kSetupAreaEnd) {
    return false;
  }
  uint32_t crc = Crc32Update(0, base, kConfigOffset);
  crc = Crc32Update(crc, base + kSetupAreaEnd, length - kSetupAreaEnd);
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
    if (c.slot_bank[i] >= kNumDxBanks) return false;
    if (c.slot_wave[i] >= STRINGS_WAVE_LAST) return false;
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

static_assert(kNumUserBanks == kNumDxUserBanks && kUserBankSize == kDxBankSize,
              "user banks: config.h and dx_banks.h disagree");

static const uint8_t* dx_user_bank[kNumUserBanks] = { NULL, NULL, NULL };

void InitDxBanks(const uint8_t* setup_area) {
  const DxUserBankHeader* h = reinterpret_cast<const DxUserBankHeader*>(
      setup_area + kDxUserBanksOffset);
  bool header_ok = h->magic == kDxUserBanksMagic && h->version == 1 &&
      h->count == kNumUserBanks &&
      Crc32(h, offsetof(DxUserBankHeader, crc)) == h->crc;
  for (int u = 0; u < kNumUserBanks; ++u) {
    const uint8_t* data = setup_area + kDxUserBankDataOffset + u * kUserBankSize;
    bool ok = header_ok && h->entry[u].crc != 0 &&
        Crc32(data, kUserBankSize) == h->entry[u].crc;
    dx_user_bank[u] = ok ? data : NULL;
  }
}

const uint8_t* DxBank(int index) {
  CONSTRAIN(index, 0, kNumDxBanks - 1);
  if (index < kNumDxBuiltInBanks) {
    return kDxBuiltInBanks[index];
  }
  int u = index - kNumDxBuiltInBanks;
  return dx_user_bank[u] ? dx_user_bank[u] : kDxBuiltInBanks[u];
}

}  // namespace poly4
