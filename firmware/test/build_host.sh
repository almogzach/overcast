#!/usr/bin/env bash
# Builds a Poly-4 host test. Usage (from the eurorack root):
#   bash poly4/test/build_host.sh <test_name>     e.g. engine_test
set -euo pipefail
NAME="$1"
mkdir -p build/poly4_test poly4/test/out
g++ -std=gnu++11 -O2 -g -DTEST -Wall -Werror -Wno-unused-local-typedefs -I. \
  -o "build/poly4_test/$NAME" \
  "poly4/test/$NAME.cc" \
  poly4/config.cc poly4/resources.cc \
  poly4/dsp/synth.cc poly4/dsp/tape_delay.cc poly4/dsp/plate_reverb.cc poly4/dsp/processor.cc \
  poly4/controls.cc poly4/ui_logic.cc \
  poly4/dsp/dx/algorithms.cc poly4/dsp/dx/dx_units.cc poly4/dsp/dx/dx_banks.cc \
  stmlib/dsp/units.cc stmlib/utils/random.cc
echo "built build/poly4_test/$NAME"
