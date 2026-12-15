#!/usr/bin/env python3
# Overcast — checks the built firmware's main loop (v1.0.1).
#
#   python3 poly4/test/main_loop_check.py build/poly4/poly4.elf
#
# The main loop polls requests that the 1 kHz SysTick sets (save, load a
# preset, calibration). If the compiler may assume nothing else changes them,
# it reads them once and turns the idle path into a branch to itself: the
# module plays, but nothing is ever saved or loaded (v0.9-v1.0). This fails
# if main() contains a branch to its own address.

import re
import subprocess
import sys


def main():
  elf = sys.argv[1]
  dump = subprocess.run(['arm-none-eabi-objdump', '-d', '--no-show-raw-insn', elf],
                        capture_output=True, text=True, check=True).stdout
  body = re.search(r'<main>:\n(.*?)\n\n', dump, re.S)
  if not body:
    print('main_loop_check: no main() in %s' % elf)
    return 1
  bad = []
  for line in body.group(1).splitlines():
    m = re.match(r'\s*([0-9a-f]+):\s+b(?:\.n|\.w)?\s+([0-9a-f]+)\s', line)
    if m and m.group(1) == m.group(2):
      bad.append(line.strip())
  if bad:
    print('main_loop_check: FAIL, main() spins on a stale value:')
    for b in bad:
      print('  ' + b)
    return 1
  print('main_loop_check: OK, main() re-reads its requests')
  return 0


if __name__ == '__main__':
  sys.exit(main())
