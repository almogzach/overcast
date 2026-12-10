// Poly-4 — fixed boot stub (MIT License).
//
// Flash sector 2 (0x08008000, 16 KB) holds only this stub and the user
// configuration block (0x08008200). The firmware proper, with its real vector
// table, starts at sector 3 (0x0800C000).
//
// The stub is plain assembly with no references into the rest of the image,
// so sector 2 is byte-identical in every build that uses this layout. The
// configurator can therefore re-flash sector 2 alone (a "quick flash": stub +
// new settings, one 16 KB block) without touching or depending on the code in
// the other sectors. The stock bootloader jumps here (SP and PC from
// 0x08008000); the stub points VTOR at the real table, loads its stack pointer
// and jumps to its reset handler. If sector 3 does not start with a Poly-4
// vector table (an older layout, or erased flash), the stub halts instead of
// running foreign code: flash the full WAV.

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
  "  movw r1, #0xc000\n"        // r1 = 0x0800C000, the real vector table
  "  movt r1, #0x0800\n"
  "  ldr r2, [r1]\n"            // its initial SP must be the top of SRAM
  "  movw r5, #0x0000\n"
  "  movt r5, #0x2002\n"
  "  cmp r2, r5\n"
  "  bne poly4_boot_halt\n"
  "  movw r0, #0xed08\n"        // SCB->VTOR
  "  movt r0, #0xe000\n"
  "  str r1, [r0]\n"
  "  dsb\n"
  "  isb\n"
  "  msr msp, r2\n"
  "  ldr r3, [r1, #4]\n"        // real Reset_Handler
  "  msr primask, r4\n"
  "  bx r3\n"
  "  .thumb_func\n"
  "  .global poly4_boot_halt\n"
  "  .type poly4_boot_halt, %function\n"
  "poly4_boot_halt:\n"
  "  b poly4_boot_halt\n"
  "  .align 2\n"
  "  .text\n"
);
