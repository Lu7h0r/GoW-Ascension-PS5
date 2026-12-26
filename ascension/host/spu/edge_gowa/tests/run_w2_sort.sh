#!/usr/bin/env bash
# The scheduler policy's sort (../w2_sort.h: W2/57B0) against the lifted code, in the module as shipped with its hooks.
#   bash host/spu/edge_gowa/tests/run_w2_sort.sh <states at 0x57B0: cap_182.bin> [scale]
# Scale 1: the captured states with their times and 60,000 made arrays (some seconds). REGEN=1 first makes
# ../w2_sort_gen.h again and compares.
set -euo pipefail
HERE="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"; ASC="$(cd "$HERE/../../../.." && pwd)"; OUT="${TMPDIR:-/tmp}/gowa-edge-test"; mkdir -p "$OUT"
S="$1"; K="${2:-1}"; M=jobmod_23a470ab7f23_e2508
if [ -n "${REGEN:-}" ]; then
  A=(--self 3,4,5,6)   # every comparison of the sort: an indirect call that goes to 0x4080
  for a in 5884 58B0 58D8 5904 5930 5958 598C 59B8 59E0 5A08 5A30 5A58 5AA4 5AC0 5AE0 5B08 5B5C 5B78 5C28 5CC8 5D98 5F98 5FC0 5FE8 60AC 615C 6204 62AC 6314; do A+=(--icall $a=3,4:4080); done
  python3 "$ASC/tools/spu_region.py" "$S" 57B0 w2srt "${A[@]}" | cmp - "$HERE/../w2_sort_gen.h"
  echo "the generated header comes out the same"
fi
bash "$HERE/rj_cc.sh" $M test_w2_sort.c "$OUT/test_w2_sort" W2/57B0
rc=0; "$OUT/test_w2_sort" "$S" states 300 || rc=1; pids=()
for s in 1 2 3; do "$OUT/test_w2_sort" "$S" vary $((20000 * K)) $s 3 & pids+=($!); done
for p in "${pids[@]}"; do wait "$p" || rc=1; done
exit $rc
