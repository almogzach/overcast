#!/usr/bin/env bash
# Rain (working name) — builds the firmware and its audio update (WAV).
# Run from anywhere; needs arm-none-eabi-gcc, make, python3 with numpy.
set -euo pipefail
ROOT="$(cd "$(dirname "$0")/.." && pwd)"
VERSION="$(sed -n 's/^VERSION *= *//p' "$ROOT/rain/VERSION.mk")"
cd "$ROOT/eurorack"
git submodule update --init stmlib stm_audio_bootloader
ln -sfn ../firmware poly4
ln -sfn ../rain rain
EXCLUDE="$(git rev-parse --git-path info/exclude)"
for link in poly4 rain; do
  grep -qx $link "$EXCLUDE" 2>/dev/null || echo $link >> "$EXCLUDE"
done
make -f rain/makefile wav
mkdir -p "$ROOT/build"
cp build/rain/rain_final.bin "$ROOT/build/rain-v$VERSION.bin"
cp build/rain/rain.wav "$ROOT/build/Rain v$VERSION firmware.wav"
echo
echo "Built Rain v$VERSION in build/"
