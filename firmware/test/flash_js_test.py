#!/usr/bin/env python3
"""Poly-4 — checks poly4/configurator/poly4_flash.js against the Python tools:
config packing (default + 200 random setups), image patching (firmware boot
checks via image_check), and the flash WAV (full and quick) byte for byte
against qpsk_wav_encoder.py. Run from the eurorack root after a firmware build."""
import json
import os
import random
import subprocess
import sys
import tempfile

sys.path.insert(0, 'poly4/tools')
import gen_config  # noqa: E402

JS = 'poly4/configurator/poly4_flash.js'
IMAGE = 'build/poly4/poly4_final.bin'
TMP = tempfile.mkdtemp()
checks = failures = 0


def check(cond, msg):
  global checks, failures
  checks += 1
  if not cond:
    failures += 1
    print('  FAIL: ' + msg)
  else:
    print('  ok:   ' + msg)


def node(script):
  path = os.path.join(TMP, 'run.js')
  open(path, 'w').write(script)
  return subprocess.run(['node', path], capture_output=True, text=True, check=True).stdout


def random_config(rng):
  cfg = json.loads(json.dumps(gen_config.CONFIG))
  for t in cfg['tables']:
    for c in t['chords']:
      c['cents'] = sorted(rng.randint(-2400, 4800) for _ in range(4))
  for nv in cfg['note_values']:
    nv['beats'] = rng.choice([rng.uniform(0.01, 16), rng.randint(1, 64) / 8.0, 0.0625])
  cfg['slot_engine'] = [rng.randrange(5) for _ in range(4)]
  cfg['slot_bank'] = [rng.randrange(6) for _ in range(4)]
  cfg['slot_wave'] = [rng.randrange(3) for _ in range(4)]
  cfg['slot_strum'] = [rng.choice([rng.random(), 0.0, 1.0]) for _ in range(4)]
  pick = lambda: rng.choice([rng.random(), rng.randint(0, 510) / 510.0, 0.0, 1.0])
  cfg['slot_values'] = [{p: pick() for p in gen_config.SLOT_PARAMS} for _ in range(4)]
  cfg['slot_drone'] = [rng.randrange(2) for _ in range(4)]
  cfg['root_at_noon'] = rng.choice([12, 24, 36, 48, 60, rng.randint(12, 60)])
  names = gen_config.PARAMS + [None]
  for layer in gen_config.LAYERS:
    cfg['layer_map'][layer] = [rng.choice(names) for _ in range(5)]
  cfg['cv_map'] = [rng.choice(names) for _ in range(3)]
  cfg['chord_cv_mode'] = rng.randrange(2)
  cfg['clock_ppqn'] = rng.choice([1, 2, 4, 24, 48, 96])
  cfg['octave_lock_default'] = rng.randrange(2)
  cfg['led_brightness'] = pick()
  cfg['output_level'] = pick()
  cfg['voct_quantize'] = rng.randrange(2)
  for p in gen_config.PARAMS:
    cfg['param_default'][p] = pick()
  cfg['defaults_id'] = rng.randrange(65536)
  return cfg


def main():
  print('config packing')
  rng = random.Random(7)
  configs = [gen_config.CONFIG] + [random_config(rng) for _ in range(200)]
  json.dump(configs, open(os.path.join(TMP, 'configs.json'), 'w'))
  out = node('''
    const F = require(%r);
    const cfgs = require(%r);
    for (const c of cfgs) console.log(Buffer.from(F.packConfig(c)).toString('hex'));
  ''' % (os.path.abspath(JS), os.path.join(TMP, 'configs.json')))
  js = out.split()
  py = [gen_config.pack_config(c).hex() for c in configs]
  check(js[0] == py[0], 'default setup: JS block == Python block')
  check(open(IMAGE, 'rb').read()[0x200:0x200 + 640].hex() == js[0],
        'default setup: JS block == block in the built firmware')
  check(js == py, '200 random setups: JS == Python (%d/%d equal)'
        % (sum(a == b for a, b in zip(js, py)), len(py)))

  print('format 3 -> 5 upgrade')
  v3 = dict(json.loads(json.dumps(gen_config.CONFIG)), version=3, slot_timbre=[0.1, 0.2, 0.3, 0.4],
            slot_character=[0.5, 0.6, 0.7, 0.8], drone_default=1)
  v3['slot_engine'] = [0, 1, 2, 3]
  for k in ('slot_values', 'slot_drone', 'root_at_noon', 'slot_bank', 'slot_wave', 'slot_strum'):
    del v3[k]
  del v3['param_default']['GLIDE']
  v3['param_default']['ATTACK'] = 0.42
  json.dump(v3, open(os.path.join(TMP, 'v3.json'), 'w'))
  up = json.loads(node('''
    const F = require(%r); const c = F.upgradeConfig(require(%r));
    console.log(JSON.stringify({c: c, errors: F.validateConfig(c), hex: Buffer.from(F.packConfig(c)).toString('hex')}));
  ''' % (os.path.abspath(JS), os.path.join(TMP, 'v3.json'))))
  c = up['c']
  check(not up['errors'] and c['version'] == 5 and c['slot_drone'] == [1, 1, 1, 1] and c['root_at_noon'] == 36
        and c['slot_bank'] == [0] * 4 and c['slot_wave'] == [0] * 4 and c['slot_strum'] == [0] * 4
        and c['slot_values'][2]['TIMBRE'] == 0.3 and c['slot_values'][3]['CHARACTER'] == 0.8
        and all(sv['ATTACK'] == 0.42 for sv in c['slot_values']) and c['param_default']['GLIDE'] == 0,
        'a v0.8 setup upgrades: shared values to every slot, one mode to all, noon kept at C2, glide off, v1.0 options at their v0.9 sound')
  v4 = dict(json.loads(json.dumps(gen_config.CONFIG)), version=4)
  for k in ('slot_bank', 'slot_wave', 'slot_strum'):
    del v4[k]
  json.dump(v4, open(os.path.join(TMP, 'v4.json'), 'w'))
  up4 = json.loads(node('''
    const F = require(%r); const c = F.upgradeConfig(require(%r));
    console.log(JSON.stringify({c: c, errors: F.validateConfig(c)}));
  ''' % (os.path.abspath(JS), os.path.join(TMP, 'v4.json'))))
  check(not up4['errors'] and up4['c']['version'] == 5 and up4['c']['slot_strum'] == [0] * 4,
        'a v0.9 setup (format 4) upgrades to format 5')
  check(up['hex'] == gen_config.pack_config(c).hex(), 'upgraded setup packs the same in JS and Python')

  print('image patching (firmware boot checks)')
  ok = True
  for k in (1, 2, 3):
    node('''
      const F = require(%r); const fs = require('fs');
      const base = new Uint8Array(fs.readFileSync(%r));
      const cfgs = require(%r);
      fs.writeFileSync(%r, F.patchImage(base, cfgs[%d]));
    ''' % (os.path.abspath(JS), os.path.abspath(IMAGE), os.path.join(TMP, 'configs.json'),
           os.path.join(TMP, 'patched.bin'), k))
    r = subprocess.run(['build/poly4_test/image_check', os.path.join(TMP, 'patched.bin')],
                       capture_output=True, text=True)
    print('    ' + r.stdout.strip())
    ok = ok and r.returncode == 0
  check(ok, 'patched images pass the firmware image + config checks')

  print('DX7 user banks')
  bank = 'poly4/dsp/dx/banks/overcast_4_orchestra.syx'
  out = json.loads(node('''
    const F = require(%r); const fs = require('fs');
    const base = new Uint8Array(fs.readFileSync(%r));
    const syx = new Uint8Array(fs.readFileSync(%r));
    const b = F.parseSyx(syx);
    const hot = new Uint8Array(syx); hot[6 + 5 * 128 + 3] = 127;  // out of range
    let sum = 0; for (let i = 6; i < 4102; ++i) sum += hot[i]; hot[4102] = (-sum) & 0x7f;
    const h = F.parseSyx(hot);
    let bad = ''; try { F.parseSyx(syx.subarray(0, 300)); } catch (e) { bad = e.message; }
    const cfg = JSON.parse(JSON.stringify(require(%r)[0]));
    cfg.user_banks = [{name: 'My orchestra', data: b.data}, null, {name: 'Clamped', data: h.data}];
    fs.writeFileSync(%r, F.patchImage(base, cfg));
    console.log(JSON.stringify({names: b.names.slice(0, 2), clamped: b.clamped, hot: h.clamped, bad,
                                errors: F.validateConfig(cfg)}));
  ''' % (os.path.abspath(JS), os.path.abspath(IMAGE), os.path.abspath(bank),
         os.path.join(TMP, 'configs.json'), os.path.join(TMP, 'banks.bin'))))
  check(out['names'][0] == 'CELLO 1' and out['clamped'] == 0 and out['hot'] == 1 and
        'no DX7 32-voice bank' in out['bad'] and not out['errors'],
        'a .syx bank reads (names, range clamp, bad files refused)')
  r = subprocess.run(['build/poly4_test/image_check', os.path.join(TMP, 'banks.bin')],
                     capture_output=True, text=True)
  print('    ' + r.stdout.strip().replace('\n', '\n    '))
  check(r.returncode == 0 and '1 "My orchestra" (voice 1 CELLO 1' in r.stdout and
        ' 2 empty' in r.stdout and '3 "Clamped"' in r.stdout,
        'the firmware accepts the user banks the page writes')

  print('flash WAV')
  for quick in (False, True):
    name = 'quick' if quick else 'full'
    data = open(IMAGE, 'rb').read()
    src = os.path.join(TMP, name + '.bin')
    open(src, 'wb').write(data[:16384] if quick else data)
    pywav = os.path.join(TMP, name + '_py.wav')
    subprocess.run(['python3', 'poly4/tools/qpsk_wav_encoder.py', '-t', 'stm32f4', '-s', '48000',
                    '-b', '12000', '-c', '6000', '-p', '256', '-o', pywav, src],
                   check=True, capture_output=True)
    jswav = os.path.join(TMP, name + '_js.wav')
    node('''
      const F = require(%r); const fs = require('fs');
      const image = new Uint8Array(fs.readFileSync(%r));
      fs.writeFileSync(%r, F.encodeWav(image, {quick: %s}));
    ''' % (os.path.abspath(JS), os.path.abspath(IMAGE), jswav, 'true' if quick else 'false'))
    a, b = open(pywav, 'rb').read(), open(jswav, 'rb').read()
    diff = sum(1 for i in range(0, min(len(a), len(b)) - 1, 2) if a[i:i + 2] != b[i:i + 2])
    check(a == b, '%s WAV: JS == Python byte for byte (%d bytes, %d differing samples)'
          % (name, len(a), diff))
  print('%d checks, %d failures' % (checks, failures))
  sys.exit(1 if failures else 0)


if __name__ == '__main__':
  main()
