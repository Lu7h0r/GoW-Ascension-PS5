#!/usr/bin/env bash
# edge3 (v00.53): builds and runs one of the edge3 tests on this PC (AVX2, WSL), with module 218's float defines
# (SPU_XFLOAT_APPROX) as the game builds it. x86-64-v3 (this PC is not a Zen: -march=znver2 would use SSE4a).
#   bash host/spu/edge_gowa/tests/run_edge3.sh f538|pl752|e3c4|unpack [trials]      TIME=1 also times both paths
set -euo pipefail
HERE="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
ASC="${ASC:-$(cd "$HERE/../../../.." && pwd)}"
KIT="$(cd "$ASC/../ps3kit" && pwd)"
OUT="${TMPDIR:-/tmp}/gowa-edge3-test"
mkdir -p "$OUT"
CC="${CC:-clang-22}"
T="${1:?f538|pl752|e3c4|unpack}"
DEFS="${DEFS:--DSPU_XFLOAT_APPROX}"
"$CC" -O2 -std=gnu17 -march=x86-64-v3 -mtune=znver2 -msse4.1 -mfma -ffp-contract=off -frounding-math -w \
    -DSPU_ASSUME_SPU_FP -DSPU_HELPERS2 -DSPU_LIFTED_TU -DSPU_LS_NO_HOOKS -DSPU_USE_DISPATCH_MT $DEFS \
    -I"$ASC/host/spu" -I"$KIT/runtime/spu" -I"$KIT/include" -I"$KIT/runtime/platform" -I"$KIT/runtime/ppu" \
    -I"$KIT/runtime/memory" -I"$KIT/runtime/syscalls" -include "$KIT/runtime/platform/ps3_declspec.h" \
    "$HERE/test_edge3_$T.c" -o "$OUT/test_edge3_$T" -lm
${PIN:-} "$OUT/test_edge3_$T" "${2:-3000}"
