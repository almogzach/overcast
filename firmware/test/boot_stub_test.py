#!/usr/bin/env python3
"""Poly-4 — emulates the stock bootloader's jump into the application
(Cortex-M4, Unicorn) and checks the sector-2 boot stub:
  1. full image: lands on the real Reset_Handler with VTOR = 0x0800C000,
     MSP = 0x20020000 and PRIMASK as it was;
  2. sector 3 not a Poly-4 table (erased, or an older layout): halts in the
     stub without touching VTOR;
  3. sector 2 is identical between two different builds except the config.
Usage: boot_stub_test.py <final.bin> [<other_build_final.bin>]"""
import struct
import sys

from unicorn import Uc, UC_ARCH_ARM, UC_MODE_THUMB, UC_MODE_MCLASS, UcError
from unicorn.arm_const import (UC_ARM_REG_PC, UC_ARM_REG_SP, UC_ARM_REG_MSP,
                               UC_ARM_REG_PRIMASK, UC_ARM_REG_R4)

APP = 0x08008000
REAL = 0x0800C000
VTOR = 0xE000ED08
checks = failures = 0


def check(cond, msg):
  global checks, failures
  checks += 1
  if not cond:
    failures += 1
    print('  FAIL: ' + msg)
  else:
    print('  ok:   ' + msg)


def run(image, primask):
  uc = Uc(UC_ARCH_ARM, UC_MODE_THUMB | UC_MODE_MCLASS)
  uc.mem_map(0x08000000, 0x100000)
  uc.mem_write(0x08000000, b'\xff' * 0x100000)   # erased flash
  uc.mem_write(APP, bytes(image))
  uc.mem_map(0x20000000, 0x20000)
  uc.mem_map(0xE000E000, 0x1000)
  uc.mem_write(VTOR, struct.pack('<I', 0x08000000))  # bootloader's table
  sp, pc = struct.unpack_from('<II', image, 0)
  # stmlib JumpTo(): MSP = [base], branch to [base + 4].
  uc.reg_write(UC_ARM_REG_MSP, sp)
  uc.reg_write(UC_ARM_REG_SP, sp)
  uc.reg_write(UC_ARM_REG_PRIMASK, primask)
  uc.reg_write(UC_ARM_REG_R4, 0x1234)
  real_reset = struct.unpack_from('<I', image, REAL - APP + 4)[0] if len(image) > REAL - APP + 8 else 0
  halt = None
  trace = []

  def hook(uc, address, size, data):
    trace.append(address)
    if address == (real_reset & ~1):
      uc.emu_stop()
    if len(trace) > 200:
      uc.emu_stop()
  from unicorn import UC_HOOK_CODE
  uc.hook_add(UC_HOOK_CODE, hook)
  try:
    uc.emu_start(pc | 1, 0, count=300)
  except UcError as e:
    return dict(error=str(e), trace=trace)
  return dict(pc=trace[-1] if trace else None, trace=trace,
              vtor=struct.unpack('<I', uc.mem_read(VTOR, 4))[0],
              msp=uc.reg_read(UC_ARM_REG_MSP),
              primask=uc.reg_read(UC_ARM_REG_PRIMASK),
              real_reset=real_reset & ~1)


def main():
  image = bytearray(open(sys.argv[1], 'rb').read())
  print('boot stub: full image')
  for pm in (0, 1):
    r = run(image, pm)
    check('error' not in r and r['pc'] == r['real_reset'],
          'PRIMASK=%d: reaches the real Reset_Handler (0x%08x)' % (pm, r.get('real_reset', 0)))
    check(r.get('vtor') == REAL, 'VTOR = 0x%08x' % r.get('vtor', 0))
    check(r.get('msp') == 0x20020000, 'MSP = 0x%08x' % r.get('msp', 0))
    check(r.get('primask') == pm, 'PRIMASK restored (%d)' % r.get('primask', -1))
    check(max(r['trace']) < 0x08008200 or r['pc'] == r['real_reset'],
          'only stub code runs before the jump')

  print('boot stub: sector 3 erased (sector 2 written alone onto a blank module)')
  blank = bytearray(image[:REAL - APP])
  r = run(blank, 0)
  halt_addr = struct.unpack_from('<I', image, 8)[0] & ~1
  check('error' not in r and r['pc'] == halt_addr, 'halts in the stub')
  check(r.get('vtor') == 0x08000000, 'VTOR untouched')

  print('boot stub: quick flash onto v0.7 (older layout: code in sector 3)')
  import os
  v07 = os.path.join(os.path.dirname(__file__), 'data', 'poly4_v0.7.bin')
  old = bytearray(open(v07, 'rb').read())
  old[:REAL - APP] = image[:REAL - APP]
  r = run(old, 0)
  check('error' not in r and r['pc'] == halt_addr, 'halts in the stub')

  if len(sys.argv) > 2:
    other = open(sys.argv[2], 'rb').read()
    a = bytearray(image[:REAL - APP]); b = bytearray(other[:REAL - APP])
    a[0x200:0x40c] = bytes(0x20c); b[0x200:0x40c] = bytes(0x20c)
    check(a == b, 'sector 2 is identical in both builds (outside the config)')
    check(image[REAL - APP:] != other[REAL - APP:], 'the builds differ after sector 2')

  print('%d checks, %d failures' % (checks, failures))
  sys.exit(1 if failures else 0)


if __name__ == '__main__':
  main()
