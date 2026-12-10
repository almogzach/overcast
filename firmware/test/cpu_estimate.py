#!/usr/bin/env python3
# Poly-4 — CPU load estimate of the real ARM code (Cortex-M4 @ 168 MHz).
#
# Runs build/poly4_bench/bench.elf (same sources and flags as the firmware)
# in the Unicorn Cortex-M4 emulator, counts every executed instruction and
# applies Cortex-M4 timings plus a model of the STM32F4 flash accelerator
# (ART: 64-line I-cache, 8-line D-cache, 5 wait states per miss at 168 MHz).
# The audio interrupt has 168,000 cycles per 32-sample block.
import subprocess
import sys

import capstone
from unicorn import Uc, UC_ARCH_ARM, UC_MODE_THUMB, UC_MODE_MCLASS, UC_HOOK_CODE, UC_HOOK_MEM_READ
from unicorn.arm_const import (UC_ARM_REG_SP, UC_ARM_REG_LR, UC_ARM_REG_R0, UC_ARM_REG_R1,
                               UC_ARM_REG_R2, UC_ARM_REG_R3, UC_CPU_ARM_CORTEX_M4)

ELF = sys.argv[1] if len(sys.argv) > 1 else 'build/poly4_bench/bench.elf'
FLASH = 0x08000000
RETURN_STUB = 0x08100000
BUDGET = 168000.0


def symbols():
  out = subprocess.run(['arm-none-eabi-nm', ELF], capture_output=True, text=True, check=True).stdout
  table = {}
  for line in out.splitlines():
    parts = line.split()
    if len(parts) == 3:
      table[parts[2]] = int(parts[0], 16)
  return table


def load():
  subprocess.run(['arm-none-eabi-objcopy', '-O', 'binary', ELF, '/tmp/bench.bin'], check=True)
  image = open('/tmp/bench.bin', 'rb').read()
  # The binary starts at the lowest loaded flash section (the config block
  # at 0x08008200 in the bench, which has no boot stub).
  heads = subprocess.run(['arm-none-eabi-objdump', '-h', ELF], capture_output=True,
                         text=True, check=True).stdout.splitlines()
  base = min(int(line.split()[4], 16) for i, line in enumerate(heads[:-1])
             if len(line.split()) >= 7 and 'LOAD' in heads[i + 1]
             and line.split()[4].startswith('08'))
  uc = Uc(UC_ARCH_ARM, UC_MODE_THUMB | UC_MODE_MCLASS)
  uc.ctl_set_cpu_model(UC_CPU_ARM_CORTEX_M4)
  uc.mem_map(FLASH, 0x00200000)
  uc.mem_write(base, image)
  uc.mem_write(RETURN_STUB, b'\xfe\xe7')  # b .
  uc.mem_map(0x20000000, 0x00020000)
  uc.mem_map(0x10000000, 0x00010000)
  return uc


class Model(object):
  def __init__(self):
    self.md = capstone.Cs(capstone.CS_ARCH_ARM, capstone.CS_MODE_THUMB | capstone.CS_MODE_MCLASS)
    self.md.detail = False
    self.cache = {}
    self.reset()

  def reset(self):
    self.active = False
    self.instructions = 0
    self.cycles = 0
    self.prev_end = None
    self.prev_branch = False
    self.icache = []
    self.dcache = []
    self.flash_reads = 0

  @staticmethod
  def lru(cache, line, size):
    if line in cache:
      cache.remove(line)
      cache.append(line)
      return True
    cache.append(line)
    if len(cache) > size:
      cache.pop(0)
    return False

  def cost(self, uc, address, size):
    if not self.active:
      return
    key = address
    entry = self.cache.get(key)
    if entry is None:
      code = bytes(uc.mem_read(address, size))
      insn = next(self.md.disasm(code, address), None)
      m = insn.mnemonic if insn else '?'
      ops = insn.op_str if insn else ''
      entry = self.classify(m, ops)
      self.cache[key] = entry
    c, is_branch = entry
    # Taken branch: the previous instruction was a branch and we did not fall through.
    if self.prev_branch and self.prev_end is not None and address != self.prev_end:
      c += 2
    if address >= FLASH and address < FLASH + 0x100000:
      line = address >> 4
      if not self.lru(self.icache, line, 64):
        prev_line = (self.prev_end - 1) >> 4 if self.prev_end else -1
        if line != prev_line + 1:  # sequential misses are hidden by the prefetcher
          c += 5
    self.prev_end = address + size
    self.prev_branch = is_branch
    self.instructions += 1
    self.cycles += c

  def classify(self, m, ops):
    base = m.split('.')[0]
    nregs = ops.count(',') + 1 if '{' in ops else 1
    if base in ('it', 'ite', 'itt', 'itee', 'ittt', 'itte', 'itet', 'itett'):
      return (0, False)
    if base in ('b', 'bx', 'cbz', 'cbnz') or (base.startswith('b') and base[1:] in
        ('eq', 'ne', 'cs', 'cc', 'hs', 'lo', 'mi', 'pl', 'vs', 'vc', 'hi', 'ls', 'ge', 'lt', 'gt', 'le')):
      return (1, True)
    if base in ('bl', 'blx'):
      return (1, True)
    if base in ('vmla', 'vmls', 'vnmla', 'vnmls', 'vfma', 'vfms', 'vfnma', 'vfnms'):
      return (3, False)
    if base in ('vdiv', 'vsqrt'):
      return (14, False)
    if base in ('vldr', 'vstr'):
      return (2, False)
    if base.startswith('vldm') or base.startswith('vstm') or base in ('vpush', 'vpop'):
      return (1 + nregs, False)
    if base.startswith('v'):
      return (1, False)
    if base in ('ldrd', 'strd'):
      return (3, False)
    if base.startswith('ldm') or base == 'pop':
      return (1 + nregs + (2 if 'pc' in ops else 0), 'pc' in ops)
    if base.startswith('stm') or base == 'push':
      return (1 + nregs, False)
    if base.startswith('ldr'):
      return (2, 'pc' in ops.split(',')[0])
    if base.startswith('str'):
      return (1, False)
    if base in ('sdiv', 'udiv'):
      return (8, False)
    if base in ('mla', 'mls') or base.startswith('smla') or base.startswith('umla'):
      return (2, False)
    return (1, False)

  def mem_read(self, uc, access, address, size, value, user):
    if not self.active:
      return
    if FLASH <= address < FLASH + 0x100000:
      self.flash_reads += 1
      if not self.lru(self.dcache, address >> 4, 8):
        self.cycles += 5


def call(uc, address, args=(), model=None):
  regs = [UC_ARM_REG_R0, UC_ARM_REG_R1, UC_ARM_REG_R2, UC_ARM_REG_R3]
  for r, v in zip(regs, args):
    uc.reg_write(r, v & 0xffffffff)
  uc.reg_write(UC_ARM_REG_SP, 0x2001f000)
  uc.reg_write(UC_ARM_REG_LR, RETURN_STUB | 1)
  uc.emu_start(address | 1, RETURN_STUB)


def run(uc, address, args):
  regs = [UC_ARM_REG_R0, UC_ARM_REG_R1, UC_ARM_REG_R2, UC_ARM_REG_R3]
  for r, v in zip(regs, args[:4]):
    uc.reg_write(r, v & 0xffffffff)
  sp = 0x2001f000 - 8
  extra = args[4] if len(args) > 4 else 0
  uc.mem_write(sp, (extra & 0xffffffff).to_bytes(4, 'little'))  # 5th argument
  uc.reg_write(UC_ARM_REG_SP, sp)
  uc.reg_write(UC_ARM_REG_LR, RETURN_STUB | 1)
  uc.emu_start(address | 1, RETURN_STUB)


def main():
  sym = symbols()
  uc = load()
  model = Model()
  # Hooks are compiled into the translated code: install them before any run.
  uc.hook_add(UC_HOOK_CODE, lambda u, a, s, d: model.cost(u, a, s))
  uc.hook_add(UC_HOOK_MEM_READ, model.mem_read)
  call(uc, sym['bench_init'])
  C = lambda character: character << 8   # CHARACTER in bits 8..15
  HEAVY = 0x10000                         # ensemble chorus, wow, tape, filter
  ORGAN = 2 << 24                         # slot 2 (now Pluck) as the organ
  WAVE2 = 1 << 27                         # Strings: saw + pulse
  scenarios = [
    ('Ensemble Strings, timbre 1, ensemble max', (0, 0, 255, C(255))),
    ('Pluck, steel, strummed', (1, 0, 115, C(128))),
    ('Pluck, string/mallet crossfade + reverse + heavy FX', (1, 1, 230, C(255) | HEAVY)),
    ('Pluck, strike every block (worst), heavy FX', (1, 1, 115, C(128) | HEAVY | 0x40000)),
    ('Vox Choir, ah, head voice', (2, 0, 128, C(255))),
    ('DX7 E.PIANO 1 (slot 4)', (3, 0, 2, C(128))),
    ('DX7 BORON A (heaviest voice)', (3, 0, 172, C(128) | (3 << 20))),
    ('DX7 BORON A + reverse + heavy FX', (3, 1, 172, C(128) | HEAVY | (3 << 20))),
    ('DX7 new voice + strike every block, heavy FX', (3, 1, 172, C(128) | HEAVY | 0x20000 | (3 << 20))),
    ('Tonewheel Organ, full registration + rotary', (1, 0, 255, C(255) | ORGAN)),
    ('Organ full + reverse delay', (1, 1, 255, C(255) | ORGAN)),
    ('Organ full + chorus/wow/tape/filter', (1, 0, 255, C(255) | HEAVY | ORGAN)),
    ('Strings max + chorus/wow/tape/filter', (0, 0, 255, C(255) | HEAVY)),
    ('Organ full + reverse + heavy FX', (1, 1, 255, C(255) | HEAVY | ORGAN)),
    ('Organ full + freeze', (1, 0, 255, C(255) | 1 | ORGAN)),
    ('FM Glass Pad, between two sets, grit', (1, 0, 160, C(255) | (4 << 24))),
    ('Strings saw + pulse, max', (0, 0, 255, C(255) | WAVE2)),
    ('DX7 strike every block (no strum), heavy FX', (3, 1, 172, C(128) | HEAVY | 0x40000 | (3 << 20))),
  ]
  worst = 0.0
  print('%-46s %9s %9s %7s' % ('scenario (ping-pong delay unless stated)', 'instr/blk', 'cycles', 'CPU'))
  for name, (engine, pattern, timbre, extra) in scenarios:
    model.reset()
    for blocks, measure in ((60, False), (6, True)):  # settle, then measure
      model.reset()
      model.active = measure
      run(uc, sym['bench_run'], (engine, pattern, timbre, blocks, extra))
    model.active = False
    blocks = 6
    per_block = model.cycles / blocks
    load_ = per_block / BUDGET
    worst = max(worst, load_)
    print('%-46s %9d %9d %6.1f%%' % (name, model.instructions // blocks, per_block, 100 * load_))
  print('\nworst case: %.1f%% of the 168,000-cycle budget per 1 ms block' % (100 * worst))


if __name__ == '__main__':
  main()
