#!/usr/bin/env bash
# run_rsx_v108.sh [draws]: v01.08's PC tests. The vertex helper's queue with labels, idle workers and index jobs (three queue lengths and the
# label switch changed while it runs), and ld_memcmp. Any wrong byte, lost or doubled job, or label out of turn: not 0.
set -e; H=$(cd "$(dirname "$0")" && pwd); V=$H/../libs/video; N=${1:-1000000}; D=$(mktemp -d); trap 'rm -rf "$D"' EXIT
CC=${CC:-clang}
awk '/^static int ld_memcmp\(/{p=1} p{print} p&&/^}/{exit}' "$V/rsx_live_draw.c" > "$D/ld_memcmp_cut.h"
$CC -O2 -mavx2 -w -I "$D" "$H/test_ld_memcmp.c" -o "$D/mc"
$CC -O2 -mavx2 -pthread -w -I "$V" "$H/test_rsx_vtx_help_queue.c" -o "$D/q"
"$D/mc" & a=$!; "$D/q" "$N" 1 & b=$!; VB=64 "$D/q" "$N" 1 & c=$!; VB=200 "$D/q" $((N/4)) 1 & d=$!; VB=48 "$D/q" "$N" 1 flip & e=$!
r=0; for p in $a $b $c $d $e; do wait $p || r=1; done; [ $r = 0 ] && echo "all right"; exit $r
