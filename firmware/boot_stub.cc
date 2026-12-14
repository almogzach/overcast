// Poly-4 — fixed boot stub with dual boot (MIT License).
//
// Flash sector 2 (0x08008000, 16 KB) holds only this stub and the user
// configuration block (0x08008200). The stub is plain assembly with no
// references into the rest of the image, so sector 2 is byte-identical in
// every build that uses this layout, and the configurator can re-flash it
// alone (a "quick flash": stub + new settings, one 16 KB block).
//
// The stock bootloader jumps here (SP and PC from 0x08008000). Since v1.1 the
// module can hold two firmwares (boot_select.h):
//
//   slot A  0x0800C000  sector 3 on: Overcast (or any single firmware)
//   slot B  0x08040000  sector 6 on: Rain, when the dual-boot WAV is flashed
//   boot record         sector 9: the slot the user chose last
//
// The stub
//   1. reads the boot record: the last word before the first erased word of
//      sector 9, if it carries the record tag (anything else means slot A);
//   2. if MODE and LOAD are both held at power-on, takes the other slot and
//      waits until both are released (so the firmware does not see them and
//      start its calibration or CPU meter);
//   3. checks that the slot starts with a vector table (initial SP = top of
//      SRAM, reset vector odd and inside the slot), else tries the other
//      slot, else halts (erased or foreign flash: flash the full WAV);
//   4. points VTOR at that table, loads its stack pointer and jumps to its
//      reset handler. The firmware records itself in the boot record when it
//      differs (boot_select.cc), so a power-on choice sticks.
// Only the firmware ever writes the boot record; the stub only reads.

asm(
  "  .section .boot_stub,\"ax\",%progbits\n"
  "  .syntax unified\n"
  "  .thumb\n"
  "  .align 2\n"
  "  .global poly4_boot_stub_vectors\n"
  "poly4_boot_stub_vectors:\n"
  "  .word 0x20020000\n"        // initial SP (stock bootloader loads it)
  "  .word poly4_boot_stub\n"   // reset
  "  .word poly4_boot_halt\n"   // NMI
  "  .word poly4_boot_halt\n"   // HardFault
  "  .word poly4_boot_halt\n"   // MemManage
  "  .word poly4_boot_halt\n"   // BusFault
  "  .word poly4_boot_halt\n"   // UsageFault
  "  .word 0, 0, 0, 0\n"
  "  .word poly4_boot_halt\n"   // SVC
  "  .word poly4_boot_halt\n"   // DebugMon
  "  .word 0\n"
  "  .word poly4_boot_halt\n"   // PendSV
  "  .word poly4_boot_halt\n"   // SysTick
  "  .thumb_func\n"
  "  .global poly4_boot_stub\n"
  "  .type poly4_boot_stub, %function\n"
  "poly4_boot_stub:\n"
  "  mrs r4, primask\n"
  "  cpsid i\n"
  // 1. Boot record (sector 9): r7 = last word before the first erased one.
  "  movw r0, #0x0000\n"
  "  movt r0, #0x080a\n"
  "  movw r6, #0x0000\n"
  "  movt r6, #0x080c\n"
  "  mvn r7, #0\n"
  "1:\n"
  "  ldr r2, [r0], #4\n"
  "  adds r3, r2, #1\n"          // erased (0xffffffff): end of the record
  "  beq 2f\n"
  "  mov r7, r2\n"
  "  cmp r0, r6\n"
  "  blo 1b\n"
  "2:\n"
  "  movs r5, #0\n"              // r5 = slot, A by default
  "  bic r2, r7, #0xff\n"
  "  movw r3, #0x5e00\n"         // record tag 0xb0075e00 | slot
  "  movt r3, #0xb007\n"
  "  cmp r2, r3\n"
  "  bne 3f\n"
  "  and r5, r7, #0xff\n"
  "  cmp r5, #1\n"
  "  it hi\n"
  "  movhi r5, #0\n"
  "3:\n"
  // 2. MODE (PC11) and LOAD (PC10) held: the other slot.
  "  movw r0, #0x3830\n"         // RCC->AHB1ENR: GPIOC clock on
  "  movt r0, #0x4002\n"
  "  ldr r1, [r0]\n"
  "  orr r1, r1, #4\n"
  "  str r1, [r0]\n"
  "  dsb\n"
  "  movw r0, #0x0800\n"         // GPIOC
  "  movt r0, #0x4002\n"
  "  ldr r1, [r0, #0]\n"         // MODER: PC10, PC11 inputs
  "  bic r1, r1, #0x00f00000\n"
  "  str r1, [r0, #0]\n"
  "  ldr r1, [r0, #0x0c]\n"      // PUPDR: pull-ups
  "  bic r1, r1, #0x00f00000\n"
  "  orr r1, r1, #0x00500000\n"
  "  str r1, [r0, #0x0c]\n"
  "  movw r2, #0x4000\n"         // let the pull-ups settle
  "4:\n"
  "  subs r2, r2, #1\n"
  "  bne 4b\n"
  "  ldr r1, [r0, #0x10]\n"      // IDR: buttons pull low
  "  tst r1, #0x0c00\n"
  "  bne 6f\n"
  "  eor r5, r5, #1\n"
  "5:\n"                         // wait until both are released, debounced
  "  movw r2, #0x0000\n"
  "  movt r2, #0x0010\n"
  "55:\n"
  "  ldr r1, [r0, #0x10]\n"
  "  and r1, r1, #0x0c00\n"
  "  cmp r1, #0x0c00\n"
  "  bne 5b\n"
  "  subs r2, r2, #1\n"
  "  bne 55b\n"
  "6:\n"
  // 3. The slot's vector table, or the other slot's, or halt.
  "  movs r6, #2\n"              // tries left
  "7:\n"
  "  movw r1, #0xc000\n"         // slot A: 0x0800C000
  "  movt r1, #0x0800\n"
  "  cbz r5, 8f\n"
  "  movw r1, #0x0000\n"         // slot B: 0x08040000
  "  movt r1, #0x0804\n"
  "8:\n"
  "  ldr r2, [r1]\n"             // initial SP must be the top of SRAM
  "  movw r3, #0x0000\n"
  "  movt r3, #0x2002\n"
  "  cmp r2, r3\n"
  "  bne 9f\n"
  "  ldr r3, [r1, #4]\n"         // reset handler: Thumb, inside the slot
  "  tst r3, #1\n"
  "  beq 9f\n"
  "  sub r7, r3, r1\n"
  "  cmp r7, #0x00080000\n"
  "  bhs 9f\n"
  // 4. Go.
  "  movw r0, #0xed08\n"         // SCB->VTOR
  "  movt r0, #0xe000\n"
  "  str r1, [r0]\n"
  "  dsb\n"
  "  isb\n"
  "  msr msp, r2\n"
  "  msr primask, r4\n"
  "  bx r3\n"
  "9:\n"
  "  eor r5, r5, #1\n"
  "  subs r6, r6, #1\n"
  "  bne 7b\n"
  "  .thumb_func\n"
  "  .global poly4_boot_halt\n"
  "  .type poly4_boot_halt, %function\n"
  "poly4_boot_halt:\n"
  "  b poly4_boot_halt\n"
  "  .align 2\n"
  "  .text\n"
);
