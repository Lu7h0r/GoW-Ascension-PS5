#!/usr/bin/env bash
# RenJob9's loops (../rj9_loops.h: R9/A924, R9/AADC, R9/5E68, R9/6FE8) against the lifted code, in the module as shipped.
#   bash host/spu/edge_gowa/tests/run_rj9_loops.sh <folder of states> [scale]    (scale 1: 100000 calls of each a seed; JOBS: seeds, 2)
# The states come from the game's Elephantaur fight: cap_1.bin (0xA924's entry), cap_2.bin (0x5E68), cap_3.bin (0xAADC), cap_4.bin (0x6FE8).
set -euo pipefail
HERE="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"; OUT="${TMPDIR:-/tmp}/gowa-edge-test"; mkdir -p "$OUT"
D="$1"; K="${2:-1}"; T="$OUT/test_rj9_loops"
EXTRA="-DEDGE_NATIVE_CHECK=1 ${EXTRA:-}" bash "$HERE/rj_cc.sh" jobmod_78608e19aeca_e7B40 test_rj9_loops.c "$T"
rc=0
for s in $(seq 1 "${JOBS:-2}"); do
  pids=()
  "$T" a924 "$D/cap_1.bin" $((100000 * K)) "$s" & pids+=($!)
  "$T" 5e68 "$D/cap_2.bin" $((100000 * K)) "$s" & pids+=($!)
  wait "${pids[0]}" || rc=1; wait "${pids[1]}" || rc=1; pids=()
  "$T" aadc "$D/cap_3.bin" $((100000 * K)) "$s" & pids+=($!)
  "$T" 6fe8 "$D/cap_4.bin" $((100000 * K)) "$s" & pids+=($!)
  wait "${pids[0]}" || rc=1; wait "${pids[1]}" || rc=1
done
exit $rc
