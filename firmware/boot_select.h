// Poly-4 — dual boot: which firmware starts (MIT License). Hardware only.
//
// Since v1.1 the module can hold two firmwares, each with its own vector
// table, its own RAM (only one runs at a time) and its own saved state:
//
//   slot A  0x0800C000 (sector 3 on)  Overcast; state in sector 11
//   slot B  0x08040000 (sector 6 on)  Rain; state in sector 10
//   sector 9                          the boot record
//
// The boot stub in sector 2 (boot_stub.cc) starts the slot named by the boot
// record, or the other one when MODE and LOAD are held at power-on. The boot
// record is a list of words appended in sector 9, newest last, each
// kBootRecordTag | slot. Appending needs no erase; the sector is erased only
// when it is full (after 32768 switches) or holds foreign data.

#ifndef POLY4_BOOT_SELECT_H_
#define POLY4_BOOT_SELECT_H_

#include <stdint.h>

namespace poly4 {

enum BootSlot {
  BOOT_SLOT_A,
  BOOT_SLOT_B,
};

const uint32_t kBootSlotAddress[2] = { 0x0800C000, 0x08040000 };
const uint32_t kBootSlotMaxSize = 0x00080000;  // as the stub's check
const uint32_t kBootRecordBase = 0x080A0000;   // sector 9
const uint32_t kBootRecordEnd = 0x080C0000;
const uint32_t kBootRecordTag = 0xb0075e00;

// The slot this firmware runs from, by the address of its vector table.
BootSlot OwnBootSlot();

inline BootSlot OtherBootSlot(BootSlot slot) {
  return slot == BOOT_SLOT_A ? BOOT_SLOT_B : BOOT_SLOT_A;
}

// What the stub checks before jumping: a vector table with SP = top of SRAM
// and a Thumb reset handler inside the slot.
bool BootSlotValid(BootSlot slot);

// The slot the boot record names (slot A when it is empty or foreign).
BootSlot BootRecordSlot();

// Appends a record for this slot (erasing sector 9 first only when it is full
// or holds foreign data). Writes nothing if the record already names it.
void WriteBootRecord(BootSlot slot);

// Records this firmware as the one to start, so that a power-on choice
// (MODE + LOAD held) sticks. Call before audio starts.
void RecordOwnBootSlot();

// Starts the other firmware: records it, then resets. The caller mutes the
// audio first.
void SwitchToOtherFirmware();

}  // namespace poly4

#endif  // POLY4_BOOT_SELECT_H_
