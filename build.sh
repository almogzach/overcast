#!/usr/bin/env bash
# Overcast for Clouds — builds the firmware, the audio update (WAV) and the
# setup page. Needs arm-none-eabi-gcc (tested with Arm GNU Toolchain
# 13.2.rel1), make, and python3 with numpy.
#
#   git clone --recursive https://github.com/almogzach/overcast.git
#   cd overcast && ./build.sh
#
# Output in build/: overcast.bin (flash image from 0x08008000), the WAV, and
# page/ (the setup page, as served from docs/).
set -euo pipefail
ROOT="$(cd "$(dirname "$0")" && pwd)"
VERSION="$(sed -n 's/^VERSION *= *//p' "$ROOT/firmware/VERSION.mk")"

# The firmware builds inside Mutable Instruments' eurorack tree (stmlib, the
# Clouds drivers, the audio bootloader encoder). Its code name there is poly4.
cd "$ROOT/eurorack"
git submodule update --init stmlib stm_audio_bootloader
ln -sfn ../firmware poly4
EXCLUDE="$(git rev-parse --git-path info/exclude)"
grep -qx poly4 "$EXCLUDE" 2>/dev/null || echo poly4 >> "$EXCLUDE"

make -f poly4/makefile wav
mkdir -p "$ROOT/build"
cp build/poly4/poly4_final.bin "$ROOT/build/overcast-v$VERSION.bin"
cp build/poly4/poly4.wav "$ROOT/build/Overcast v$VERSION firmware.wav"
python3 poly4/configurator/build_page.py "$VERSION" build/poly4/poly4_final.bin "$ROOT/build"
echo
echo "Built Overcast v$VERSION in build/"
