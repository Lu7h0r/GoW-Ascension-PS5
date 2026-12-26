#!/usr/bin/env bash
# edge-gpu3: builds and runs test_gpu_trim.c (GOWA_EDGE_GPU_TRIM: the 54-byte packer trimmed against as it is) on this PC
# (AVX2, WSL), with the plugin modules' defines as the game builds them. x86-64-v3 (this PC is not a Zen).
#   bash host/spu/edge_gowa/tests/run_gpu_trim.sh [trials]      TIME=1 also times both
set -euo pipefail
HERE="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
ASC="${ASC:-$(cd "$HERE/../../../.." && pwd)}"
KIT="$(cd "$ASC/../ps3kit" && pwd)"
OUT="${TMPDIR:-/tmp}/gowa-etrim-test"
mkdir -p "$OUT"
CC="${CC:-clang-22}"
DEFS="${DEFS:--DSPU_XFLOAT_RESULT_CHECK}"
"$CC" -O2 -std=gnu17 -march=x86-64-v3 -mtune=znver2 -msse4.1 -mfma -ffp-contract=off -frounding-math -w \
    -DSPU_ASSUME_SPU_FP -DSPU_HELPERS2 -DSPU_LIFTED_TU -DSPU_LS_NO_HOOKS -DSPU_USE_DISPATCH_MT $DEFS \
    -I"$ASC/host/spu" -I"$KIT/runtime/spu" -I"$KIT/include" -I"$KIT/runtime/platform" -I"$KIT/runtime/ppu" \
    -I"$KIT/runtime/memory" -I"$KIT/runtime/syscalls" -include "$KIT/runtime/platform/ps3_declspec.h" \
    "$HERE/test_gpu_trim.c" -o "$OUT/test_gpu_trim" -lm
${PIN:-} "$OUT/test_gpu_trim" "${1:-3000}"
