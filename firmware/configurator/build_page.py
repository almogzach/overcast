#!/usr/bin/env python3
"""Poly-4 — packages the setup page (run from the eurorack root after a
firmware build):
  <out>/page/index.html, poly4_flash.js, firmware.json   (hosted artifact)
  <out>/Overcast v<ver> setup page (offline).html           (one file, no network
                                                           except web fonts)
Usage: build_page.py <version> <final.bin> <out_dir>"""
import base64
import json
import os
import shutil
import sys
import zlib

sys.path.insert(0, os.path.join(os.path.dirname(__file__), '..', 'tools'))
import gen_config  # noqa: E402
import gen_dx_banks  # noqa: E402

HERE = os.path.dirname(os.path.abspath(__file__))


def main():
  version, image_path, out = sys.argv[1:4]
  image = open(image_path, 'rb').read()
  if image[0x200:0x200 + 640] != gen_config.pack_config(gen_config.CONFIG):
    sys.exit('the image does not hold the factory setup block')
  defaults = json.loads(json.dumps(gen_config.CONFIG))
  # Voice names of the built-in DX7 banks (the page lists them for TIMBRE).
  voice_names = []
  for bank_file, _ in gen_dx_banks.BANKS:
    body = gen_dx_banks.read_bank(os.path.join(HERE, '..', 'dsp', 'dx', 'banks', bank_file))
    voice_names.append([body[v * 128 + 118:v * 128 + 128].decode('ascii').rstrip() for v in range(32)])
  firmware = {
    'firmware': version,
    'config_version': gen_config.CONFIG['version'],
    'image_crc32': zlib.crc32(image) & 0xffffffff,
    'image_bytes': len(image),
    'defaults': defaults,
    'dx_voice_names': voice_names,
    'image_base64': base64.b64encode(image).decode('ascii'),
  }
  page = os.path.join(out, 'page')
  os.makedirs(page, exist_ok=True)
  html = open(os.path.join(HERE, 'index.html')).read()
  js = open(os.path.join(HERE, 'poly4_flash.js')).read()
  if 'firmware <b>v' + version + '</b>' not in html:
    sys.exit('index.html is not labelled for firmware v' + version)
  open(os.path.join(page, 'index.html'), 'w').write(html)
  shutil.copy(os.path.join(HERE, 'poly4_flash.js'), page)
  json.dump(firmware, open(os.path.join(page, 'firmware.json'), 'w'), separators=(',', ':'))
  # Offline copy: the script and the firmware inlined.
  blob = json.dumps(firmware, separators=(',', ':')).replace('<', '\\u003c')
  offline = html.replace('<script src="poly4_flash.js"></script>',
                         '<script>window.POLY4_FIRMWARE = ' + blob + ';</script>\n<script>\n' + js + '\n</script>')
  if offline == html:
    sys.exit('script tag not found')
  path = os.path.join(out, 'Overcast v%s setup page (offline).html' % version)
  open(path, 'w').write(offline)
  print('page: %s (%d KB firmware.json); offline: %s (%d KB)' % (
    page, os.path.getsize(os.path.join(page, 'firmware.json')) // 1024, path, os.path.getsize(path) // 1024))


if __name__ == '__main__':
  main()
