#!/usr/bin/env bash
# v00.99: builds and runs test_vec3_once.c on this PC (AVX2), with the plugin modules' defines.
#   bash host/spu/edge_gowa/tests/run_vec3_once.sh [calls] [seed]     TIME=1 times
set -euo pipefail
HERE="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
ASC="${ASC:-$(cd "$HERE/../../../.." && pwd)}"
KIT="$(cd "$ASC/../ps3kit" && pwd)"
OUT="${OUT:-${TMPDIR:-/tmp}/gowa-vec3-test}"
mkdir -p "$OUT"
CC="${CC:-clang-22}"
"$CC" -O2 -std=gnu17 -march=x86-64-v3 -mtune=znver2 -msse4.1 -mfma -ffp-contract=off -frounding-math -fno-strict-aliasing -w \
    -DSPU_ASSUME_SPU_FP -DSPU_HELPERS2 -DSPU_LIFTED_TU -DSPU_LS_NO_HOOKS -DSPU_USE_DISPATCH_MT ${DEFS:--DSPU_XFLOAT_RESULT_CHECK} \
    -I"$ASC/host/spu" -I"$KIT/runtime/spu" -I"$KIT/include" -I"$KIT/runtime/platform" -I"$KIT/runtime/ppu" \
    -I"$KIT/runtime/memory" -I"$KIT/runtime/syscalls" -include "$KIT/runtime/platform/ps3_declspec.h" ${EXTRA:-} \
    "$HERE/test_vec3_once.c" -o "$OUT/test_vec3_once" -lm -lpthread
${PIN:-} "$OUT/test_vec3_once" "${1:-5000}" "${2:-0}"
