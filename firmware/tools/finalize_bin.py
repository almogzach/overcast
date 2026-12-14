#!/usr/bin/env python3
# Poly-4 — seals the configuration block of a firmware image.
#
#   finalize_bin.py <in.bin> <in.elf> <out.bin>
#
# Locates the config block (symbol kFlashConfig, expected at 0x08008200),
# checks magic/version/size, writes the CRC32 (zlib) of the first 520 bytes
# into the crc field, then checks the vector table and that the image stays
# below slot B of the dual boot (0x08040000, sector 6). Finally appends the
# image footer (magic, length, CRC32 of the image without the config block,
# ~CRC32) that the firmware verifies at every boot.
import struct
import subprocess
import sys
import zlib

APP_BASE = 0x08008000
CONFIG_ADDRESS = 0x08008200
CONFIG_SIZE = 640
CONFIG_MAGIC = 0x46433450
APP_LIMIT = 0x08040000  # v1.1: slot B (Rain, dual boot) starts at sector 6
REAL_VECTORS = 0x0800C000  # sector 3
IMAGE_MAGIC = 0x4d493450


def symbol_address(elf, name_fragment, exact=False):
  out = subprocess.run(['arm-none-eabi-nm', '-C', elf], capture_output=True,
                       text=True, check=True).stdout
  for line in out.splitlines():
    parts = line.split(' ', 2)
    if len(parts) != 3:
      continue
    name = parts[2]
    if (name == name_fragment) if exact else name.endswith(name_fragment):
      return int(parts[0], 16)
  return None


def main():
  src, elf, dst = sys.argv[1:4]
  image = bytearray(open(src, 'rb').read())
  address = symbol_address(elf, 'poly4::kFlashConfig')
  if address != CONFIG_ADDRESS:
    sys.exit('config block at %s, expected 0x%08x' % (
        hex(address) if address else 'nowhere', CONFIG_ADDRESS))
  offset = address - APP_BASE
  magic, version, size = struct.unpack_from('<IHH', image, offset)
  if magic != CONFIG_MAGIC or size != CONFIG_SIZE:
    sys.exit('bad config header: magic %08x size %d' % (magic, size))
  crc = zlib.crc32(bytes(image[offset:offset + CONFIG_SIZE - 4])) & 0xffffffff
  struct.pack_into('<I', image, offset + CONFIG_SIZE - 4, crc)

  # Sector 2: boot stub vectors (jumps to the real table in sector 3).
  sp, reset = struct.unpack_from('<II', image, 0)
  if sp != 0x20020000:
    sys.exit('unexpected initial stack pointer %08x' % sp)
  if not (APP_BASE < reset < CONFIG_ADDRESS) or not (reset & 1):
    sys.exit('boot stub reset vector %08x not in the stub' % reset)
  if symbol_address(elf, 'g_pfnVectors', exact=True) != REAL_VECTORS:
    sys.exit('real vector table not at 0x%08x' % REAL_VECTORS)
  sp, reset = struct.unpack_from('<II', image, REAL_VECTORS - APP_BASE)
  if sp != 0x20020000:
    sys.exit('unexpected initial stack pointer %08x (real table)' % sp)
  if not (REAL_VECTORS < reset < APP_BASE + len(image)) or not (reset & 1):
    sys.exit('unexpected reset vector %08x' % reset)
  # Sector 2 beyond the stub and the config must be empty fill.
  tail = image[offset + CONFIG_SIZE:REAL_VECTORS - APP_BASE]
  if any(b != tail[0] for b in tail):
    sys.exit('sector 2 holds more than the stub and the config')
  # The firmware finds the footer at the end of the .data load image.
  sidata = symbol_address(elf, '_sidata', exact=True)
  sdata = symbol_address(elf, '_sdata', exact=True)
  edata = symbol_address(elf, '_edata', exact=True)
  image_end = sidata + (edata - sdata)
  if image_end - APP_BASE != len(image):
    sys.exit('image end mismatch: bin %d bytes, _sidata + data = %d'
             % (len(image), image_end - APP_BASE))
  while len(image) % 4:
    image.append(0xff)
  image_crc = seal_crc(image, offset)
  image += struct.pack('<IIII', IMAGE_MAGIC, len(image), image_crc,
                       image_crc ^ 0xffffffff)
  if APP_BASE + len(image) > APP_LIMIT:
    sys.exit('image too large: overlaps slot B (sector 6, dual boot)')

  open(dst, 'wb').write(image)
  print('config block @0x%08x v%d crc %08x; image %d bytes (footer crc %08x);'
        ' SP=%08x Reset=%08x'
        % (address, version, crc, len(image), image_crc, sp, reset))


SETUP_AREA_END = 0x4000  # v1.0: config block + user DX7 banks, end of sector 2


def seal_crc(image, config_offset):
  """CRC32 of the image without the setup area (config block and user DX7
  banks, 0x200 to the end of sector 2), which the configurator rewrites."""
  crc = zlib.crc32(bytes(image[:config_offset]))
  crc = zlib.crc32(bytes(image[SETUP_AREA_END:]), crc)
  return crc & 0xffffffff


if __name__ == '__main__':
  main()
