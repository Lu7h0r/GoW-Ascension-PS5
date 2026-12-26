#!/usr/bin/env bash
# v00.99: builds and runs test_pl74c_trim.c on this PC (AVX2), with the plugin modules' defines.
#   bash host/spu/edge_gowa/tests/run_pl74c_trim.sh [calls] [seed]     ALL=1 every input (~1 min), TIME=1 times
#   OLD=<pl_0074C580.h without the loop> to compare against that file (default: this tree's with the switch at 0)
set -euo pipefail
HERE="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
ASC="${ASC:-$(cd "$HERE/../../../.." && pwd)}"
KIT="$(cd "$ASC/../ps3kit" && pwd)"
OUT="${OUT:-${TMPDIR:-/tmp}/gowa-pl74c-test}"
mkdir -p "$OUT"
CC="${CC:-clang-22}"
F=(-O2 -std=gnu17 -march=x86-64-v3 -mtune=znver2 -msse4.1 -mfma -ffp-contract=off -frounding-math -fno-strict-aliasing -w
   -DSPU_ASSUME_SPU_FP -DSPU_HELPERS2 -DSPU_LIFTED_TU -DSPU_LS_NO_HOOKS -DSPU_USE_DISPATCH_MT -DSPU_XFLOAT_RESULT_CHECK
   -I"$ASC/host/spu" -I"$KIT/runtime/spu" -I"$KIT/include" -I"$KIT/runtime/platform" -I"$KIT/runtime/ppu"
   -I"$KIT/runtime/memory" -I"$KIT/runtime/syscalls" -include "$KIT/runtime/platform/ps3_declspec.h" ${EXTRA:-})
"$CC" "${F[@]}" -DREF -DPACKER_H="\"${OLD:-edge_otavix/pl_0074C580.h}\"" -c "$HERE/test_pl74c_trim.c" -o "$OUT/ref.o"
"$CC" "${F[@]}" "$HERE/test_pl74c_trim.c" "$OUT/ref.o" -o "$OUT/test_pl74c_trim" -lm -lpthread
${PIN:-} "$OUT/test_pl74c_trim" "${1:-20000}" "${2:-0}"
