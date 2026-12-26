#!/usr/bin/env bash
# RenJob9's native (../rj9_job.h: R9/8448) against the lifted code, in the module as shipped with its hooks.
#   bash host/spu/edge_gowa/tests/run_rj9_job.sh <states at 0x8478: cap_14.bin> [scale] [more states of the job, any address..]
# Scale 1: the captured states with their times and 40,000 variations from all the states given: about three minutes, 2
# processes. REGEN=1 first makes ../rj9_job_gen.h again and compares.
set -euo pipefail
HERE="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"; ASC="$(cd "$HERE/../../../.." && pwd)"; OUT="${TMPDIR:-/tmp}/gowa-edge-test"; mkdir -p "$OUT"
S="$1"; K="${2:-1}"; M=jobmod_78608e19aeca_e7B40
if [ -n "${REGEN:-}" ]; then
  python3 "$ASC/tools/spu_region.py" "$S" 8448 rj9j --jump 6188=6230,62A0,6318,64D8 --lanes --consts BE20-C120 \
    --icall 46CC=3,4:4260,42D0,4380,4450,52F0 --icall A124=3 --icall 93EC=3 --icall 53B4=3 \
    --hand "5CC8=r9j_cull!>5E34:14s,15s,16s,17s,80s,82s,83s,84s,85v,86v:" --hand "5EC0=r9j_same!>5FDC:16s,15s,17s,29s:30s" \
    --step "70E0=r9j_lights:26s,19s,17s,18s,27v:19s,17s,18s" --step "AAC8=r9j_second:22s,23s,24s,94s:22s,23s,24s" \
    --step "A924=r9j_joints:1s,81s,83s,85s,87s,88s,89s,90s,91s,92s,93s,94s,95s:81s,83s,85s,87s,88s,90s,91s" | cmp - "$HERE/../rj9_job_gen.h"
  echo "the generated header comes out the same"
fi
cat "$S" "${@:3}" > "$OUT/rj9_states.bin"
bash "$HERE/rj_cc.sh" $M test_job.c "$OUT/test_job9" R9/8448 & a=$!
EXTRA=-DRJ_MARK bash "$HERE/rj_cc.sh" $M test_job.c "$OUT/test_job9_vary" R9/8448 & b=$!
wait $a; wait $b
rc=0; "$OUT/test_job9" "$OUT/rj9_states.bin" states 100 > "$OUT/rj9_states.txt" || { rc=1; grep DIFF "$OUT/rj9_states.txt" | head; }
tail -1 "$OUT/rj9_states.txt"; pids=()
for s in 1 2; do "$OUT/test_job9_vary" "$OUT/rj9_states.bin" vary $((20000 * K)) $s 3 ${COV:+"$COV"} & pids+=($!); done
for p in "${pids[@]}"; do wait "$p" || rc=1; done
exit $rc
