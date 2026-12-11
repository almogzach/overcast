#!/usr/bin/env python3
"""Poly-4 — drives the setup page in headless Chromium: loads it, checks for
script errors, edits a setup through the UI, builds full and quick flash
files, and checks them: the page's WAV must equal the Python tools' WAV for
the same setup, decode exactly with the bootloader code, and pass the
firmware's boot checks. Screenshots at 1280 and 390 px.
Usage: page_test.py <page_dir> <shots_dir>"""
import base64
import functools
import http.server
import json
import os
import struct
import subprocess
import sys
import zlib
import threading

sys.path.insert(0, 'poly4/tools')
import gen_config  # noqa: E402
from playwright.sync_api import sync_playwright  # noqa: E402

checks = failures = 0


def check(cond, msg):
  global checks, failures
  checks += 1
  print(('  ok:   ' if cond else '  FAIL: ') + msg)
  if not cond:
    failures += 1


def serve(directory):
  handler = functools.partial(http.server.SimpleHTTPRequestHandler, directory=directory)
  handler.log_message = lambda *a: None
  httpd = http.server.ThreadingHTTPServer(('127.0.0.1', 0), handler)
  threading.Thread(target=httpd.serve_forever, daemon=True).start()
  return httpd.server_address[1]


def grab_wav(page):
  b64 = page.evaluate('''async () => {
    const a = document.querySelector('#result audio');
    const buf = new Uint8Array(await (await fetch(a.src)).arrayBuffer());
    let s = ''; for (let i = 0; i < buf.length; i += 0x8000) s += String.fromCharCode.apply(null, buf.subarray(i, i + 0x8000));
    return btoa(s); }''')
  return base64.b64decode(b64)


def py_user_banks(image, banks):
  # Independent Python copy of the page's writeUserBanks (config.h layout).
  if not banks or not any(banks):
    return
  header = bytearray(108)
  struct.pack_into('<IHH', header, 0, 0x58443450, 1, 3)
  for u in range(3):
    data = bytes(4096)
    if banks[u]:
      data = base64.b64decode(banks[u]['data'])
      name = banks[u]['name'].encode('ascii', 'replace')[:27]
      struct.pack_into('<I', header, 8 + u * 32, zlib.crc32(data) & 0xffffffff)
      header[12 + u * 32:12 + u * 32 + len(name)] = name
    image[0x800 + u * 4096:0x800 + (u + 1) * 4096] = data
  struct.pack_into('<I', header, 104, zlib.crc32(bytes(header[:104])) & 0xffffffff)
  image[0x600:0x600 + 108] = header


def py_wav(cfg, quick, tmp):
  image = bytearray(open('build/poly4/poly4_final.bin', 'rb').read())
  image[0x200:0x200 + 640] = gen_config.pack_config(cfg)
  py_user_banks(image, cfg.get('user_banks'))
  src = os.path.join(tmp, 'img.bin')
  open(src, 'wb').write(image[:16384] if quick else image)
  out = os.path.join(tmp, 'py.wav')
  subprocess.run(['python3', 'poly4/tools/qpsk_wav_encoder.py', '-t', 'stm32f4', '-s', '48000', '-b',
                  '12000', '-c', '6000', '-p', '256', '-o', out, src], check=True, capture_output=True)
  return open(out, 'rb').read(), bytes(image)


def main():
  page_dir, shots = sys.argv[1:3]
  os.makedirs(shots, exist_ok=True)
  port = serve(page_dir)
  errors = []
  with sync_playwright() as p:
    browser = p.chromium.launch()
    ctx = browser.new_context(viewport={'width': 1280, 'height': 900})
    page = ctx.new_page()
    page.on('pageerror', lambda e: errors.append(str(e)))
    page.on('console', lambda m: errors.append(m.text) if m.type == 'error' and 'fonts.g' not in m.text and 'ERR_' not in m.text else None)
    page.goto('http://127.0.0.1:%d/index.html' % port)
    page.wait_for_selector('#bigknobs .knob')
    check(not errors, 'loads without script errors %s' % errors[:3])
    check('factory setup' in page.inner_text('#barline'), 'opens on the factory setup')
    jobs = page.eval_on_selector_all('#bigknobs .kjob, #smlknobs .kjob', 'els => els.map(e => e.textContent)')
    check(jobs[:3] == ['Chord', 'Spread (voicing)', 'Pitch, C1 at noon'] and jobs[4:] == ['Filter cutoff', 'Timbre', 'Character'],
          'engine screen knobs: %s' % jobs)
    page.screenshot(path=os.path.join(shots, 'laptop-top.png'))
    page.screenshot(path=os.path.join(shots, 'laptop-full.png'), full_page=True)
    # Edit through the UI.
    page.click('.tab[data-s=FX_1]')
    check(page.inner_text('#bigknobs .knob[data-k=POSITION] .kjob') == 'Delay time', 'delay screen: POSITION = delay time')
    page.select_option('#map-TEXTURE', 'DELAY_MIX')
    page.select_option('#map-BLEND', 'NONE')
    page.select_option('select[data-eng="1"]', '3')
    # v1.0: a DX7 user bank (.syx) into user bank 1, slot 3 plays it, voice 4;
    # slot 4 strums; slot 1 Strings on pulse.
    check('E.PIANO 1' in page.inner_text('#slotcards') and 'STRINGS 2' in page.inner_text('#slotcards'),
          'DX7 slots list their voices (STRINGS 2, E.PIANO 1)')
    page.set_input_files('input[data-ubload="0"]', 'poly4/dsp/dx/banks/plaits_1_bass_synth.syx')
    page.wait_for_selector('input[data-ubname="0"]')
    check('plaits_1_bass_synth' in page.input_value('input[data-ubname="0"]'), 'a .syx loads into user bank 1')
    page.fill('input[data-ubname="0"]', 'My basses')
    page.set_input_files('input[data-ubload="1"]', 'poly4/makefile')
    page.wait_for_timeout(300)
    check("Couldn't load that bank" in page.inner_text('#uberr-1'), 'a file that is not a bank is refused')
    page.select_option('select[data-bank="2"]', '5')
    check('User 1 · My basses' in page.inner_text('select[data-bank="2"]'), 'the bank menu shows the user bank by name')
    page.select_option('#sv-2-TIMBRE', str((3 + .5) / 32))
    page.eval_on_selector('#strum-3', "e => { e.value = 96; e.dispatchEvent(new Event('input', {bubbles: true})); }")
    check(page.inner_text('#ostrum-3') == '30 ms', 'strum shows ms (%s)' % page.inner_text('#ostrum-3'))
    page.select_option('select[data-wave="0"]', '1')
    page.click('.ttab[data-t="2"]')
    page.select_option('select[data-lib="0"]', '3')
    page.fill('input[data-ci="1"][data-cj="2"]', '6.5')
    page.select_option('#ppqn', '24')
    page.check('input[name=mode0][value="1"]')  # slot 1: triggered -> drone
    page.eval_on_selector('#sv-3-ATTACK', "e => { e.value = 128; e.dispatchEvent(new Event('input', {bubbles: true})); }")
    page.select_option('#noon', '36')
    check('Pitch, C2 at noon' in page.inner_text('#bigknobs'), 'PITCH label follows the noon setting')
    page.click('.tab[data-s=SYNTH]')
    page.click('[data-vs="2"]')
    check(page.inner_text('#brand').startswith('Slot 3') and 'DX7' in page.inner_text('#brand'),
          'engine screen: the lights pick which slot the knobs show (%s)' % page.inner_text('#brand'))
    page.click('.tab[data-s=FX_4]')
    check(page.inner_text('#bigknobs .knob[data-k=SIZE] .kjob') == 'Glide', 'Master page: SIZE = glide')
    page.fill('#setupname', 'Test patch')
    page.click('#save')
    page.wait_for_timeout(200)
    check('changes from factory' in page.inner_text('#barline') and 'Test patch' in page.inner_text('#barline'),
          'status bar: %s' % page.inner_text('#barline'))
    check('Delay, TEXTURE: Delay mix' in page.inner_text('#changes'), 'change list names the remap')
    warns = page.inner_text('#mapwarns')
    check('Wow and flutter' in warns, 'warns that wow & flutter is on no knob')
    draft = page.evaluate("JSON.parse(localStorage.getItem('poly4.setup.draft.v1'))")
    cfg = draft['cfg']
    check(cfg['slot_bank'] == [0, 0, 5, 4] and cfg['slot_wave'][0] == 1 and abs(cfg['slot_strum'][3] - 96 / 255) < 1e-9
          and abs(cfg['slot_values'][2]['TIMBRE'] - 3.5 / 32) < 1e-9 and cfg['user_banks'][0]['name'] == 'My basses'
          and cfg['user_banks'][1] is None, 'v1.0 slot options and user bank held')
    check(cfg['slot_engine'] == [0, 3, 4, 4] and cfg['clock_ppqn'] == 24 and cfg['slot_drone'] == [1, 0, 0, 0]
          and cfg['root_at_noon'] == 36 and abs(cfg['slot_values'][3]['ATTACK'] - 128 / 255) < 1e-9
          and cfg['tables'][2]['chords'][1]['cents'][2] == 650 and cfg['tables'][2]['chords'][0]['name'] == 'm7',
          'setup holds the edits')
    tmp = '/tmp/pagetest'
    for quick in (False, True):
      page.check('input[name=kind][value=%s]' % ('quick' if quick else 'full'))
      page.click('#build')
      page.wait_for_selector('#result audio', timeout=20000)
      wav = grab_wav(page)
      ref, image = py_wav(dict(cfg, defaults_id=0), quick, tmp)
      name = 'quick' if quick else 'full'
      check(wav == ref, '%s: page WAV == Python WAV (%d bytes, %.1f s)' % (name, len(wav), (len(wav) - 44) / 96000))
      open(os.path.join(tmp, name + '.wav'), 'wb').write(wav)
      exp = os.path.join(tmp, name + '.bin')
      open(exp, 'wb').write(image[:16384] if quick else image)
      r = subprocess.run(['build/poly4_test/demod_verify', os.path.join(tmp, name + '.wav'), exp, '0.3'],
                         capture_output=True, text=True)
      check('mismatches=0' in r.stdout and 'error=no' in r.stdout, '%s: bootloader decode %s'
            % (name, r.stdout.strip().splitlines()[-1]))
    open(os.path.join(tmp, 'img_full.bin'), 'wb').write(image)
    r = subprocess.run(['build/poly4_test/image_check', os.path.join(tmp, 'img_full.bin')], capture_output=True, text=True)
    check(r.returncode == 0 and '1 "My basses"' in r.stdout,
          'built image passes the firmware checks, user bank accepted: ' + r.stdout.strip().replace('\n', ' | '))
    page.check('#fresh')
    page.check('input[name=kind][value=quick]')
    page.click('#build')
    page.wait_for_selector('#result audio')
    wav = grab_wav(page)
    open(os.path.join(tmp, 'fresh.wav'), 'wb').write(wav)
    check('Starts from these values once' in page.inner_text('#result'), 'fresh start shown in the result')
    # Saved list, reload keeps the draft.
    check('Test patch' in page.inner_text('#slist'), 'saved setup listed')
    page.reload()
    page.wait_for_selector('#bigknobs .knob')
    check('Test patch' in page.inner_text('#barline'), 'reload keeps the setup')
    page.click('.tab[data-s=FX_1]')
    page.wait_for_timeout(400)
    page.screenshot(path=os.path.join(shots, 'laptop-delay.png'))
    # Phone.
    m = browser.new_context(viewport={'width': 390, 'height': 844}, device_scale_factor=2, is_mobile=True, has_touch=True)
    mp = m.new_page()
    mp.on('pageerror', lambda e: errors.append(str(e)))
    mp.goto('http://127.0.0.1:%d/index.html' % port)
    mp.wait_for_selector('#bigknobs .knob')
    wide = mp.evaluate('document.documentElement.scrollWidth')
    check(wide <= 390, 'phone: no sideways scroll (%d px)' % wide)
    boxes = mp.eval_on_selector_all('#smlknobs .kval span', 'els => els.map(e => { const r = e.getBoundingClientRect(); return [r.left, r.right, r.top]; })')
    rows = {}
    for l, r, t in boxes:
      rows.setdefault(round(t), []).append((l, r))
    overlap = any(a[1] > b[0] + 0.5 for row in rows.values() for a, b in zip(sorted(row), sorted(row)[1:]))
    check(not overlap, 'phone: knob value labels do not overlap')
    mp.screenshot(path=os.path.join(shots, 'phone-top.png'))
    mp.screenshot(path=os.path.join(shots, 'phone-full.png'), full_page=True)
    check(not errors, 'no script errors overall %s' % errors[:3])
    browser.close()
  print('%d checks, %d failures' % (checks, failures))
  sys.exit(1 if failures else 0)


if __name__ == '__main__':
  main()
