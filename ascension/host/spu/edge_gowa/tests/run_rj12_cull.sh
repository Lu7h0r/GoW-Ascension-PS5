#!/usr/bin/env bash
# RenJob12's culling natives (../rj12_cull.h) against the lifted job, in the module as shipped.
#   bash host/spu/edge_gowa/tests/run_rj12_cull.sh <states dir> [trials]     (default 20000 a part, 10000 for the last two; three at once)
#   TIME=1 bash host/spu/edge_gowa/tests/run_rj12_cull.sh <states dir>       ns a call, lifted and native
# The states (cap_49..64.bin) come from the game: work/rj-cap of the build tree or the folder they were captured to.
# SEED=n: other random states. MARCH=-march=znver2: for the console's CPU.
set -euo pipefail
HERE="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"; OUT="${TMPDIR:-/tmp}/gowa-edge-test"; mkdir -p "$OUT"
M=jobmod_c7742cdceab6_e8F70
if [ -n "${TIME:-}" ]; then
  bash "$HERE/rj_cc.sh" $M test_rj12_cull.c "$OUT/time_rj12_cull"; exec "$OUT/time_rj12_cull" "$1" time
fi
EXTRA="-DEDGE_NATIVE_CHECK=1 ${EXTRA:-}" bash "$HERE/rj_cc.sh" $M test_rj12_cull.c "$OUT/test_rj12_cull"
N="${2:-20000}"; S="${SEED:-1}"; rc=0; pids=()
(ONLY=B128 "$OUT/test_rj12_cull" "$1" "$((N / 2))" "$S") & pids+=($!)
(ONLY=job "$OUT/test_rj12_cull" "$1" "$((N / 2))" "$S") & pids+=($!)
(for p in A074 6A80 9570; do ONLY=$p "$OUT/test_rj12_cull" "$1" "$N" "$S" || exit 1; done) & pids+=($!)
for p in "${pids[@]}"; do wait "$p" || rc=1; done
exit $rc
