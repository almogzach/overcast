#!/usr/bin/env bash
# Builds poly4/test/headroom_test with the saturator probes (from the
# eurorack root).
set -euo pipefail
mkdir -p build/poly4_test
g++ -std=gnu++11 -O2 -g -DTEST -DPOLY4_PROBES -Wall -Werror -Wno-unused-local-typedefs -I. \
  -o build/poly4_test/headroom_test \
  poly4/test/headroom_test.cc \
  poly4/config.cc poly4/resources.cc \
  poly4/dsp/synth.cc poly4/dsp/tape_delay.cc poly4/dsp/plate_reverb.cc poly4/dsp/processor.cc \
  poly4/dsp/dx/algorithms.cc poly4/dsp/dx/dx_units.cc poly4/dsp/dx/dx_banks.cc \
  stmlib/dsp/units.cc stmlib/utils/random.cc
echo "built build/poly4_test/headroom_test"
