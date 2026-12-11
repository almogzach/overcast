#!/usr/bin/env python3
"""Makes a variant of a built image with different factory setup values (the
config block at 0x08008200), and its flash WAV. The image CRC skips the setup
area, so nothing else changes.

  python3 poly4/tools/config_variant.py build/poly4/poly4_final.bin \\
      "out/Overcast v1.0-beta6 firmware (PITCH noon C0).wav" root_at_noon=12

Any top-level key of gen_config.CONFIG can be set (integers only).
Run from the eurorack root. Check the result with image_check and
demod_verify.
"""

import copy
import os
import subprocess
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
import gen_config  # noqa: E402

CONFIG_OFFSET = 0x200  # 0x08008200 - 0x08008000


def main():
    if len(sys.argv) < 4:
        sys.exit(__doc__)
    src, wav = sys.argv[1], sys.argv[2]
    image = bytearray(open(src, 'rb').read())
    factory = gen_config.pack_config(gen_config.CONFIG)
    if bytes(image[CONFIG_OFFSET:CONFIG_OFFSET + len(factory)]) != factory:
        sys.exit('%s: config block differs from gen_config.CONFIG (stale build?)' % src)
    cfg = copy.deepcopy(gen_config.CONFIG)
    for item in sys.argv[3:]:
        key, value = item.split('=', 1)
        if key not in cfg:
            sys.exit('unknown config key: %s' % key)
        cfg[key] = int(value, 0)
    block = gen_config.pack_config(cfg)
    assert len(block) == len(factory)
    image[CONFIG_OFFSET:CONFIG_OFFSET + len(block)] = block
    os.makedirs(os.path.dirname(os.path.abspath(wav)), exist_ok=True)
    bin_path = os.path.splitext(wav)[0] + '.bin'
    open(bin_path, 'wb').write(image)
    subprocess.check_call([
        sys.executable, os.path.join(HERE, 'qpsk_wav_encoder.py'),
        '-t', 'stm32f4', '-s', '48000', '-b', '12000', '-c', '6000', '-p', '256',
        '-o', wav, bin_path])
    print('wrote %s and %s' % (bin_path, wav))


if __name__ == '__main__':
    main()
