#!/usr/bin/env bash
# RenJob10's natives (../rj10_vis.h: R10/8820, R10/89E0, R10/6160) against the lifted code, in the module as shipped.
#   bash host/spu/edge_gowa/tests/run_rj10.sh <folder of states> [scale]    (scale 1 = about half a minute; JOBS: seeds, 3)
# The states come from the game (12 of each entry): cap_17.bin (0x89E0), cap_18.bin (0x8820), cap_21.bin (0x9FD8),
# cap_24.bin (0x6160).
set -euo pipefail
HERE="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"; OUT="${TMPDIR:-/tmp}/gowa-edge-test"; mkdir -p "$OUT"
D="$1"; K="${2:-1}"
bash "$HERE/rj_cc.sh" jobmod_bf8bf67dc387_e6978 test_rj10_vis.c "$OUT/test_rj10_vis" R10/89E0
rc=0; pids=()
for s in $(seq 1 "${JOBS:-3}"); do "$OUT/test_rj10_vis" "$D" $((20000 * K)) "$s" 2>/dev/null & pids+=($!); done
for p in "${pids[@]}"; do wait "$p" || rc=1; done
exit $rc
