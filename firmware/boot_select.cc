// Poly-4 — dual boot: which firmware starts (MIT License). Hardware only.

#include "poly4/boot_select.h"

#include <stm32f4xx_conf.h>

extern "C" const uint32_t g_pfnVectors[];  // startup_stm32f4xx.s

namespace poly4 {

namespace {

inline const volatile uint32_t* Words(uint32_t address) {
  return reinterpret_cast<const volatile uint32_t*>(address);
}

inline bool IsRecord(uint32_t word) {
  return (word & 0xffffff00) == kBootRecordTag && (word & 0xff) <= 1;
}

}  // namespace

BootSlot OwnBootSlot() {
  uint32_t vectors = reinterpret_cast<uint32_t>(g_pfnVectors);
  return vectors >= kBootSlotAddress[BOOT_SLOT_B] ? BOOT_SLOT_B : BOOT_SLOT_A;
}

bool BootSlotValid(BootSlot slot) {
  uint32_t base = kBootSlotAddress[slot];
  const volatile uint32_t* table = Words(base);
  uint32_t sp = table[0];
  uint32_t reset = table[1];
  return sp == 0x20020000 && (reset & 1) && reset - base < kBootSlotMaxSize;
}

BootSlot BootRecordSlot() {
  // Exactly as the stub: the last word before the first erased one.
  uint32_t last = 0xffffffff;
  for (uint32_t a = kBootRecordBase; a < kBootRecordEnd; a += 4) {
    uint32_t word = *Words(a);
    if (word == 0xffffffff) {
      break;
    }
    last = word;
  }
  return IsRecord(last) ? static_cast<BootSlot>(last & 0xff) : BOOT_SLOT_A;
}

void WriteBootRecord(BootSlot slot) {
  if (BootRecordSlot() == slot) {
    return;
  }
  // The next erased word; a foreign word on the way (or a full sector)
  // means the sector has to be erased first.
  uint32_t address = kBootRecordBase;
  bool erase = false;
  while (address < kBootRecordEnd) {
    uint32_t word = *Words(address);
    if (word == 0xffffffff) {
      break;
    }
    if (!IsRecord(word)) {
      erase = true;
    }
    address += 4;
  }
  if (address >= kBootRecordEnd) {
    erase = true;
  }
  FLASH_Unlock();
  FLASH_ClearFlag(FLASH_FLAG_EOP | FLASH_FLAG_OPERR | FLASH_FLAG_WRPERR |
                  FLASH_FLAG_PGAERR | FLASH_FLAG_PGPERR | FLASH_FLAG_PGSERR);
  if (erase) {
    FLASH_EraseSector(FLASH_Sector_9, VoltageRange_3);
    address = kBootRecordBase;
  }
  FLASH_ProgramWord(address, kBootRecordTag | static_cast<uint32_t>(slot));
  FLASH_Lock();
}

void RecordOwnBootSlot() {
  BootSlot own = OwnBootSlot();
  // Only a dual-boot module needs a record: with no other firmware, the stub
  // falls back to this one anyway, and the empty record already means A.
  if (BootSlotValid(OtherBootSlot(own))) {
    WriteBootRecord(own);
  }
}

void SwitchToOtherFirmware() {
  BootSlot other = OtherBootSlot(OwnBootSlot());
  if (!BootSlotValid(other)) {
    return;
  }
  WriteBootRecord(other);
  NVIC_SystemReset();
}

}  // namespace poly4
