#!/usr/bin/env bash
# Builds the DX7 engine micro-benchmark (from the eurorack root).
set -euo pipefail
OUT=build/poly4_dx_bench
mkdir -p $OUT
FLAGS="-g -O2 -Wall -Werror -Wno-unused-local-typedefs -Wno-strict-aliasing -fasm -finline -finline-functions-called-once -fdata-sections -ffunction-sections -fshort-enums -fno-move-loop-invariants -fno-unwind-tables -I. -DGCC_ARMCM4 -DSTM32F40_41xxx -DSTM32F4XX -DARM_MATH_CM4 -D__FPU_PRESENT -DAPPLICATION -DF_CPU=168000000L -mcpu=cortex-m4 -mthumb -mfloat-abi=hard -mfpu=fpv4-sp-d16 -mthumb-interwork -funroll-loops -fno-math-errno -mfp16-format=ieee -fno-exceptions -fno-rtti -std=gnu++11 -Wno-deprecated"
OBJS=""
for src in poly4/test/dx_bench.cc poly4/resources.cc poly4/dsp/dx/dx_banks.cc \
           poly4/dsp/dx/algorithms.cc poly4/dsp/dx/dx_units.cc \
           stmlib/dsp/units.cc stmlib/utils/random.cc; do
  obj=$OUT/$(basename ${src%.cc}).o
  arm-none-eabi-g++ $FLAGS -c $src -o $obj
  OBJS="$OBJS $obj"
done
arm-none-eabi-g++ -mcpu=cortex-m4 -mthumb -mfloat-abi=hard -mfpu=fpv4-sp-d16 \
  -T poly4/poly4_flash.ld -nostartfiles -Wl,--gc-sections \
  -Wl,-u,bench_init -Wl,-u,bench_run \
  -Wl,--defsym=Reset_Handler=main -o $OUT/bench.elf $OBJS -lm
echo "built $OUT/bench.elf"
