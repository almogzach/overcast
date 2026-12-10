#!/usr/bin/env python3
"""Poly-4 — quick flash end to end: the browser builder (poly4_flash.js) makes
a sector-2-only WAV for a changed setup from build A; the real bootloader code
decodes it; the decoded sector is laid over a *different* build B already on
the module; the result must pass the firmware's image and config checks and
boot through the stub. Usage: quick_flash_test.py <build_a.bin> <build_b.bin>"""
import json
import os
import subprocess
import sys
import tempfile

sys.path.insert(0, 'poly4/tools')
import gen_config  # noqa: E402

TMP = tempfile.mkdtemp()
checks = failures = 0


def check(cond, msg):
  global checks, failures
  checks += 1
  print(('  ok:   ' if cond else '  FAIL: ') + msg)
  if not cond:
    failures += 1


def main():
  a, b = sys.argv[1:3]
  cfg = json.loads(json.dumps(gen_config.CONFIG))
  cfg['slot_engine'] = [3, 3, 1, 0]
  cfg['slot_drone'] = [0, 0, 0, 0]
  cfg['root_at_noon'] = 36
  cfg['param_default']['DELAY_MIX'] = 0.55
  cfg['tables'][0]['chords'][0]['cents'] = [0, 700, 1200, 1600]
  cfg['defaults_id'] = 0x2b7e
  json.dump(cfg, open(os.path.join(TMP, 'cfg.json'), 'w'))
  js = os.path.abspath('poly4/configurator/poly4_flash.js')
  script = '''
    const F = require(%r); const fs = require('fs');
    const base = new Uint8Array(fs.readFileSync(%r));
    const image = F.patchImage(base, require(%r));
    fs.writeFileSync(%r, image);
    const wav = F.encodeWav(image, {quick: true});
    fs.writeFileSync(%r, wav);
    console.log(F.wavSeconds(wav).toFixed(1));
  ''' % (js, os.path.abspath(a), os.path.join(TMP, 'cfg.json'),
         os.path.join(TMP, 'patched.bin'), os.path.join(TMP, 'quick.wav'))
  open(os.path.join(TMP, 'q.js'), 'w').write(script)
  seconds = subprocess.run(['node', os.path.join(TMP, 'q.js')], capture_output=True,
                           text=True, check=True).stdout.strip()
  print('quick WAV: %s s' % seconds)
  patched = open(os.path.join(TMP, 'patched.bin'), 'rb').read()
  sector = patched[:16384]
  open(os.path.join(TMP, 'sector.bin'), 'wb').write(sector)
  for gain in ('1.0', '0.25', '0.1'):
    r = subprocess.run(['/tmp/demod_verify', os.path.join(TMP, 'quick.wav'),
                        os.path.join(TMP, 'sector.bin'), gain], capture_output=True, text=True)
    last = r.stdout.strip().splitlines()[-1]
    check('mismatches=0' in last and 'blocks=1' in last and 'eot=yes' in last and 'error=no' in last,
          'bootloader decodes one block, then ends (gain %s): %s' % (gain, last))
  module = bytearray(open(b, 'rb').read())
  module[:16384] = sector
  path = os.path.join(TMP, 'module.bin')
  open(path, 'wb').write(module)
  r = subprocess.run(['build/poly4_test/image_check', path], capture_output=True, text=True)
  print('    ' + r.stdout.strip())
  check(r.returncode == 0, 'build B + quick-flashed sector: image and config checks pass')
  check('defaults_id 11134' in r.stdout and 'engines 3310' in r.stdout and 'modes 0000' in r.stdout
        and 'noon 36' in r.stdout,
        'the module now has the new setup')
  r = subprocess.run(['python3', 'poly4/test/boot_stub_test.py', path], capture_output=True, text=True)
  check(r.returncode == 0, 'boots through the stub into build B (%s)' % r.stdout.strip().splitlines()[-1])
  print('%d checks, %d failures' % (checks, failures))
  sys.exit(1 if failures else 0)


if __name__ == '__main__':
  main()
