#!/usr/bin/env bash
# Builds and runs test_d640_fast on this PC (AVX2 + FMA, WSL), with module 218's float defines as the game builds it:
#   bash host/spu/edge_gowa/tests/run_d640_fast.sh [calls] [seed]     TIME=1 times instead; PIN="taskset -c 2"
#   MASKS=<part>/<parts>: instead, every mask pattern about the hand-over; FLIP=1: the switches changed all the time meanwhile
#   OLD=<file>: the native's header as it was, to compare with (default: the header itself with both switches at 0)
#   EXTRA=...: more compiler flags (-fsanitize=address,undefined)
set -euo pipefail
HERE="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
ASC="${ASC:-$(cd "$HERE/../../../.." && pwd)}"
KIT="$(cd "$ASC/../ps3kit" && pwd)"
OUT="${OUT:-${TMPDIR:-/tmp}/gowa-d640-test}"
mkdir -p "$OUT"
O=(); [ -n "${OLD:-}" ] && O=("-DOLD_H=\"$OLD\"")
"${CC:-clang-22}" -O2 -std=gnu17 -march=x86-64-v3 -mtune=znver2 -msse4.1 -mfma -ffp-contract=off -frounding-math -fno-strict-aliasing -w ${EXTRA:-} \
    -DSPU_ASSUME_SPU_FP -DSPU_HELPERS2 -DSPU_LIFTED_TU -DSPU_LS_NO_HOOKS -DSPU_USE_DISPATCH_MT -DSPU_XFLOAT_APPROX "${O[@]}" \
    ${PRE:-} -I"$ASC/host/spu" -I"$KIT/runtime/spu" -I"$KIT/include" -I"$KIT/runtime/platform" -I"$KIT/runtime/ppu" \
    -I"$KIT/runtime/memory" -I"$KIT/runtime/syscalls" -include "$KIT/runtime/platform/ps3_declspec.h" \
    "$HERE/test_d640_fast.c" -o "$OUT/test_d640_fast" -lm -lpthread
${PIN:-} "$OUT/test_d640_fast" "${1:-200000}" "${2:-0}"
