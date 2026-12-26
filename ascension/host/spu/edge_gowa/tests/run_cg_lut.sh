#!/usr/bin/env bash
# The colour table's reuse (../cg_lut.h) against the lifted 0x42F8, in the module as shipped.
#   bash host/spu/edge_gowa/tests/run_cg_lut.sh <states.bin> [trials]     (default 3000 a seed; JOBS=n: n seeds at once, 4)
# The states come from the game's town: work/rj-cap/cap_1.bin of the build tree.
set -euo pipefail
HERE="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"; OUT="${TMPDIR:-/tmp}/gowa-edge-test"; mkdir -p "$OUT"
bash "$HERE/rj_cc.sh" jobmod_875ff4359459_e3830 test_cg_lut.c "$OUT/test_cg_lut"
rc=0; pids=()
for s in $(seq 1 "${JOBS:-4}"); do "$OUT/test_cg_lut" "$1" "${2:-3000}" "$s" & pids+=($!); done
for p in "${pids[@]}"; do wait "$p" || rc=1; done
exit $rc
