#!/usr/bin/env python3
# Overcast — CPU of the DX7 engine alone, every built-in voice (cpu_estimate model).
import sys
sys.argv = [sys.argv[0], sys.argv[1] if len(sys.argv) > 1 else '../build/poly4_dx_bench/bench.elf']
import cpu_estimate as ce
from unicorn import UC_HOOK_CODE, UC_HOOK_MEM_READ

sym = ce.symbols()
uc = ce.load()
model = ce.Model()
uc.hook_add(UC_HOOK_CODE, lambda u, a, s, d: model.cost(u, a, s))
uc.hook_add(UC_HOOK_MEM_READ, model.mem_read)
ce.call(uc, sym['bench_init'])
names = []
data = open('/tmp/plaits_banks.bin', 'rb').read()
rows = []
for bank in range(3):
  for patch in range(32):
    name = data[bank * 4096 + patch * 128 + 118: bank * 4096 + patch * 128 + 128].decode('latin1').strip()
    # Strike block (patch load + setup + retrigger), then steady blocks.
    model.reset(); model.active = True
    ce.run(uc, sym['bench_run'], (bank, patch, 1, 1))
    strike = model.cycles
    ce.run(uc, sym['bench_run'], (bank, patch, 20, 0)) if False else None
    model.active = False
    ce.run(uc, sym['bench_run'], (bank, patch, 20, 0))
    model.reset(); model.active = True
    ce.run(uc, sym['bench_run'], (bank, patch, 4, 0))
    steady = model.cycles / 4
    model.active = False
    rows.append((steady, strike, bank, patch, name))
rows.sort()
for steady, strike, bank, patch, name in rows[-6:]:
  print('%d.%02d %-10s steady %6d cyc %5.1f%%   strike block %6d cyc %5.1f%%' % (
      bank + 1, patch + 1, name, steady, 100 * steady / ce.BUDGET, strike, 100 * strike / ce.BUDGET))
print('lightest: %.1f%%, median %.1f%%, heaviest steady %.1f%%, heaviest strike %.1f%%' % (
    100 * rows[0][0] / ce.BUDGET, 100 * rows[len(rows) // 2][0] / ce.BUDGET,
    100 * rows[-1][0] / ce.BUDGET, 100 * max(r[1] for r in rows) / ce.BUDGET))
