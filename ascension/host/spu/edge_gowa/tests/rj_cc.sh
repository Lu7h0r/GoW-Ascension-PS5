#!/usr/bin/env bash
# rj_cc.sh <module dir> <test.c> <out> [hook name]: builds a test that runs one lifted module as shipped (rj_host.h), with
# the title's float defines. With a hook name the test counts how often that native ran to its end (RJ_ID).
set -euo pipefail
HERE="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
ASC="$(cd "$HERE/../../../.." && pwd)"
KIT="$(cd "$ASC/../ps3kit" && pwd)"
MOD="${RJ_MODSRC:-$ASC/src/spu/$1/spu_recomp.c}"
ID=()
if [ -n "${4:-}" ]; then
  n="$(grep -o "edge_hook_name([0-9]*, \"$4\"" "$MOD" | grep -o '([0-9]*' | tr -d '(' | head -1)" || true
  [ -n "$n" ] || { echo "$4: not in $1 (tools/edge_hooks.py apply src/spu)" >&2; exit 2; }
  ID=(-DEDGE_NATIVE_CHECK=1 "-DRJ_ID=$n")
fi
"${CC:-clang-22}" -std=gnu17 -O2 ${MARCH:--march=x86-64-v3} -msse4.1 -mfma -ffp-contract=off -frounding-math -w -fno-strict-aliasing ${EXTRA:-} \
  -DSPU_ASSUME_SPU_FP -DSPU_XFLOAT_RESULT_CHECK -DSPU_HELPERS2 -DSPU_LS_NO_HOOKS -DSPU_USE_DISPATCH_MT "${ID[@]}" "-DRJ_SRC=\"$MOD\"" \
  -I"$HERE" -I"$KIT/runtime/spu" -I"$KIT/include" -I"$KIT/runtime/platform" -I"$KIT/runtime/ppu" -I"$KIT/runtime/memory" -I"$KIT/runtime/syscalls" \
  -I"$ASC/host/spu" -include "$KIT/runtime/platform/ps3_declspec.h" "$HERE/$2" -o "$3" -lm
