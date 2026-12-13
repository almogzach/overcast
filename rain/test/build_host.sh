#!/usr/bin/env bash
# Builds a Rain host test or tool. Usage (from the eurorack root):
#   bash rain/test/build_host.sh <name>      e.g. render, rain_test
set -euo pipefail
NAME="$1"
mkdir -p build/rain_test
g++ -std=gnu++11 -O2 -g -DTEST -Wall -Werror -Wno-unused-local-typedefs -I. \
  -o "build/rain_test/$NAME" \
  "rain/test/$NAME.cc" \
  rain/generator.cc rain/state.cc rain/controls.cc $(ls rain/ui.cc 2>/dev/null) \
  rain/dsp/lane.cc rain/dsp/rain_processor.cc \
  poly4/config.cc poly4/resources.cc \
  poly4/dsp/tape_delay.cc poly4/dsp/plate_reverb.cc \
  poly4/dsp/dx/algorithms.cc poly4/dsp/dx/dx_units.cc poly4/dsp/dx/dx_banks.cc \
  stmlib/dsp/units.cc stmlib/utils/random.cc
echo "built build/rain_test/$NAME"
