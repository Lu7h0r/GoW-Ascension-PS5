#!/usr/bin/env bash
# The joints job's native (../jnt_step.h: G6/AE90) against the lifted code, in the module as shipped with its hooks.
#   bash host/spu/edge_gowa/tests/run_jnt.sh <states at 0xAE90: cap_90.bin> [scale] [more states of the job, any address..]
# Scale 1: the captured states with their times and 28,000 variations of the whole job from all the states given: about
# five minutes, 2 processes. FN="8DC0=<states at it> 7770=<states at it> .." does 12,000 of each such function on its own
# as well. REGEN=1 first makes ../jnt_step_gen.h again and compares.
set -euo pipefail
HERE="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"; ASC="$(cd "$HERE/../../../.." && pwd)"; OUT="${TMPDIR:-/tmp}/gowa-edge-test"; mkdir -p "$OUT"
S="$1"; K="${2:-1}"; M=jobmod_1bdd67b54c3b_e7F60
if [ -n "${REGEN:-}" ]; then
  python3 "$ASC/tools/spu_region.py" "$S" AE90 jnt --consts C1B0-C3E0 --lanes --ext 8FE0=3 \
    --hand "9FB8=jl_c9fb8!>9FC8:2s,5s,8v:5s" \
    --hand "5A00=jl_c5a00>5C08:7s,8s,9s,6v,47s:43s,26s,41v,37v" \
    --hand "5C40=jl_c5c40>5E50:34s,47s,37v:43s,44s,41v" \
    --hand "74E0=jl_c74e0>76F8:1s,89s,92s,93v,99s,101s,95v,96v,97v,98v:90s,94s,100s" \
    --hand "4ED0=jl_c4ed0>50C4:15s,21s,82s,51s,20v,23v,31v,36v,35v,40v:52s,44s,33s,38s" \
    --hand "5198=jl_c5198>534C:17s,21s,82s,47s,26v,41v,28v:48s,40s,33s,35s" \
    --hand "5908=jl_c5908>59B8:18s,17v,19v,20v,21v:11s,14s" \
    --hand "57C8=jl_c57c8>5854:11s,13v,21s:15s,16s,12s" | cmp - "$HERE/../jnt_step_gen.h"
  echo "the generated header comes out the same"
fi
cat "$S" "${@:3}" > "$OUT/jnt_states.bin"
EXTRA=-DJOB=6 bash "$HERE/rj_cc.sh" $M test_job.c "$OUT/test_job6" G6/AE90 & a=$!
EXTRA="-DJOB=6 -DRJ_MARK" bash "$HERE/rj_cc.sh" $M test_job.c "$OUT/test_job6_vary" G6/AE90 & b=$!
wait $a; wait $b; [ -z "${FN:-}" ] || bash "$HERE/rj_cc.sh" $M test_jnt_vary.c "$OUT/test_jnt_vary" G6/AE90
rc=0; "$OUT/test_job6" "$S" states 100 || rc=1
two() {   # a test with two seeds side by side
  local s pids=(); for s in "$1" $(($1 + 1)); do "${@:2}" "$s" 3 ${COV:+"$COV"} & pids+=($!); done
  for s in "${pids[@]}"; do wait "$s" || rc=1; done
}
for s in 1 3 5 7; do two $s "$OUT/test_job6_vary" "$OUT/jnt_states.bin" vary $((3500 * K)); done
for f in ${FN:-}; do two 1 "$OUT/test_jnt_vary" "${f#*=}" "${f%%=*}" $((6000 * K)); done
exit $rc
