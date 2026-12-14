#!/usr/bin/env python3
"""Poly-4 — emulates the stock bootloader's jump into the application
(Cortex-M4, Unicorn) and checks the sector-2 boot stub (v1.1, dual boot):
  1. single image: lands on the real Reset_Handler with VTOR = 0x0800C000,
     MSP = 0x20020000 and PRIMASK as it was, and nothing but the stub runs
     before the jump;
  2. dual boot: the boot record in sector 9 picks slot A or B (last record
     wins; foreign or unknown words mean A); MODE + LOAD held at power-on
     pick the other slot, and the jump waits until both are released;
  3. a slot without a vector table falls back to the other slot; with
     neither, the stub halts without touching VTOR (erased module, or a
     quick flash onto an older layout);
  4. sector 2 is identical between two different builds except the config.
Usage: boot_stub_test.py <final.bin> [<other_build_final.bin>]
       [--dual <dual_image.bin>]"""
import os
import struct
import sys

from unicorn import (Uc, UC_ARCH_ARM, UC_MODE_THUMB, UC_MODE_MCLASS, UcError,
                     UC_HOOK_CODE, UC_HOOK_MEM_READ)
from unicorn.arm_const import (UC_ARM_REG_SP, UC_ARM_REG_MSP, UC_ARM_REG_PC,
                               UC_ARM_REG_PRIMASK, UC_ARM_REG_R4)

APP = 0x08008000
SLOT_A = 0x0800C000
SLOT_B = 0x08040000
RECORD = 0x080A0000
RECORD_END = 0x080C0000
TAG = 0xb0075e00
VTOR = 0xE000ED08
GPIOC_IDR = 0x40020810
BUTTONS = 0x0c00  # PC10 (LOAD), PC11 (MODE); pressed = low
checks = failures = 0


def check(cond, msg):
  global checks, failures
  checks += 1
  if not cond:
    failures += 1
    print('  FAIL: ' + msg)
  else:
    print('  ok:   ' + msg)


def fake_slot(base, reset_offset=0x101):
  """A minimal vector table: SP = top of SRAM, Thumb reset handler."""
  return struct.pack('<II', 0x20020000, base + reset_offset)


def run(flash, primask=0, held_reads=0, record=None):
  """flash: dict address -> bytes. held_reads: number of IDR reads that see
  MODE + LOAD pressed (0 = never pressed). Returns where it went."""
  uc = Uc(UC_ARCH_ARM, UC_MODE_THUMB | UC_MODE_MCLASS)
  uc.mem_map(0x08000000, 0x100000)
  uc.mem_write(0x08000000, b'\xff' * 0x100000)   # erased flash
  for address, data in flash.items():
    uc.mem_write(address, bytes(data))
  if record is not None:
    uc.mem_write(RECORD, bytes(record))
  uc.mem_map(0x20000000, 0x20000)
  uc.mem_map(0x40020000, 0x4000)                  # GPIOA..I, RCC
  uc.mem_write(GPIOC_IDR, struct.pack('<I', 0xffff))
  uc.mem_map(0xE000E000, 0x1000)
  uc.mem_write(VTOR, struct.pack('<I', 0x08000000))  # bootloader's table
  sp, pc = struct.unpack_from('<II', flash[APP], 0)
  # stmlib JumpTo(): MSP = [base], branch to [base + 4].
  uc.reg_write(UC_ARM_REG_MSP, sp)
  uc.reg_write(UC_ARM_REG_SP, sp)
  uc.reg_write(UC_ARM_REG_PRIMASK, primask)
  uc.reg_write(UC_ARM_REG_R4, 0x1234)

  state = dict(reads=0, left=None)

  def on_idr(uc, access, address, size, value, data):
    state['reads'] += 1
    pressed = state['reads'] <= held_reads
    uc.mem_write(GPIOC_IDR, struct.pack('<I', 0xffff & ~(BUTTONS if pressed else 0)))

  def on_leave(uc, address, size, data):
    # First instruction outside the stub (sector 2 below the config).
    state['left'] = address
    uc.emu_stop()

  uc.hook_add(UC_HOOK_MEM_READ, on_idr, begin=GPIOC_IDR, end=GPIOC_IDR + 3)
  uc.hook_add(UC_HOOK_CODE, on_leave, begin=APP + 0x200, end=0x08100000)
  try:
    uc.emu_start(pc | 1, 0, count=20000000)
  except UcError as e:
    return dict(error=str(e))
  return dict(left=state['left'], pc=uc.reg_read(UC_ARM_REG_PC),
              vtor=struct.unpack('<I', uc.mem_read(VTOR, 4))[0],
              msp=uc.reg_read(UC_ARM_REG_MSP),
              primask=uc.reg_read(UC_ARM_REG_PRIMASK),
              reads=state['reads'])


def records(*slots):
  return b''.join(struct.pack('<I', TAG | s) for s in slots)


def main():
  args = sys.argv[1:]
  dual_path = None
  if '--dual' in args:
    i = args.index('--dual')
    dual_path = args[i + 1]
    del args[i:i + 2]
  image = bytearray(open(args[0], 'rb').read())
  stub_sector = bytes(image[:SLOT_A - APP])
  halt_addr = struct.unpack_from('<I', image, 8)[0] & ~1
  reset_a = struct.unpack_from('<I', image, SLOT_A - APP + 4)[0] & ~1
  b_table = fake_slot(SLOT_B)
  reset_b = (SLOT_B + 0x101) & ~1

  print('boot stub: single image (slot A only)')
  for pm in (0, 1):
    r = run({APP: image}, primask=pm)
    check('error' not in r and r['left'] == reset_a,
          'PRIMASK=%d: reaches the real Reset_Handler (0x%08x)' % (pm, reset_a))
    check(r.get('vtor') == SLOT_A, 'VTOR = 0x%08x' % r.get('vtor', 0))
    check(r.get('msp') == 0x20020000, 'MSP = 0x%08x' % r.get('msp', 0))
    check(r.get('primask') == pm, 'PRIMASK restored (%d)' % r.get('primask', -1))
  r = run({APP: image}, held_reads=50)
  check(r.get('left') == reset_a and r.get('vtor') == SLOT_A,
        'MODE + LOAD held, no slot B: falls back to slot A')
  check(r.get('reads', 0) > 50, 'waits for the buttons to be released first')
  r = run({APP: image}, record=records(1))
  check(r.get('left') == reset_a, 'record says B, no slot B: slot A')

  print('boot stub: dual boot')
  dual = {APP: image, SLOT_B: b_table}
  r = run(dual)
  check(r.get('left') == reset_a and r.get('vtor') == SLOT_A,
        'empty record: slot A')
  r = run(dual, record=records(1))
  check(r.get('left') == reset_b and r.get('vtor') == SLOT_B,
        'record B: slot B (VTOR 0x%08x)' % r.get('vtor', 0))
  check(r.get('msp') == 0x20020000, 'slot B: MSP from its table')
  r = run(dual, record=records(1, 0, 1, 0))
  check(r.get('left') == reset_a, 'records B A B A: the last wins (A)')
  r = run(dual, record=records(0, 1, 0, 1))
  check(r.get('left') == reset_b, 'records A B A B: the last wins (B)')
  r = run(dual, record=records(1), held_reads=80)
  check(r.get('left') == reset_a, 'record B, MODE + LOAD held: slot A')
  check(r.get('reads', 0) > 80, '... after the buttons are released')
  r = run(dual, held_reads=80)
  check(r.get('left') == reset_b, 'empty record, MODE + LOAD held: slot B')
  r = run(dual, record=struct.pack('<I', TAG | 7))
  check(r.get('left') == reset_a, 'unknown slot in the record: slot A')
  r = run(dual, record=b'\x00' * 64)
  check(r.get('left') == reset_a, 'foreign data in sector 9: slot A')
  full = records(*([0, 1] * ((RECORD_END - RECORD) // 8)))
  r = run(dual, record=full)
  check(r.get('left') == reset_b, 'sector 9 full of records (last B): slot B')
  r = run({APP: stub_sector, SLOT_B: b_table})
  check(r.get('left') == reset_b and r.get('vtor') == SLOT_B,
        'slot A erased: falls back to slot B')
  bad = {APP: image, SLOT_B: struct.pack('<II', 0x20020000, SLOT_B + 0x100)}
  r = run(bad, record=records(1))
  check(r.get('left') == reset_a, 'slot B reset vector not Thumb: slot A')
  far = {APP: image, SLOT_B: struct.pack('<II', 0x20020000, 0x080F0001)}
  r = run(far, record=records(1))
  check(r.get('left') == reset_a, 'slot B reset vector outside the slot: slot A')

  print('boot stub: nothing to start')
  r = run({APP: stub_sector})
  check('error' not in r and r.get('left') is None and r.get('pc') == halt_addr,
        'sectors 3 and 6 erased: halts in the stub')
  check(r.get('vtor') == 0x08000000, 'VTOR untouched')
  v07 = os.path.join(os.path.dirname(__file__), 'data', 'poly4_v0.7.bin')
  old = bytearray(open(v07, 'rb').read())
  old[:SLOT_A - APP] = stub_sector
  r = run({APP: old})
  check('error' not in r and r.get('left') is None and r.get('pc') == halt_addr,
        'quick flash onto v0.7 (code in sector 3): halts in the stub')

  if dual_path:
    print('boot stub: the real dual image')
    d = bytearray(open(dual_path, 'rb').read())
    real_b = struct.unpack_from('<I', d, SLOT_B - APP + 4)[0] & ~1
    check(d[:0x200] == stub_sector[:0x200], 'same stub as this build')
    r = run({APP: d})
    check(r.get('left') == struct.unpack_from('<I', d, SLOT_A - APP + 4)[0] & ~1,
          'empty record: Overcast')
    r = run({APP: d}, record=records(1))
    check(r.get('left') == real_b and r.get('vtor') == SLOT_B,
          'record B: Rain (0x%08x)' % real_b)
    r = run({APP: d}, held_reads=40)
    check(r.get('left') == real_b, 'MODE + LOAD held: Rain')

  if args[1:]:
    other = open(args[1], 'rb').read()
    a = bytearray(image[:SLOT_A - APP]); b = bytearray(other[:SLOT_A - APP])
    a[0x200:0x40c] = bytes(0x20c); b[0x200:0x40c] = bytes(0x20c)
    check(a == b, 'sector 2 is identical in both builds (outside the config)')
    check(image[SLOT_A - APP:] != other[SLOT_A - APP:],
          'the builds differ after sector 2')

  print('%d checks, %d failures' % (checks, failures))
  sys.exit(1 if failures else 0)


if __name__ == '__main__':
  main()
