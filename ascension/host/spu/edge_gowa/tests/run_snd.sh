#!/usr/bin/env bash
# The two sound jobs' functions as natives (../snd_common.h, ../snd_31107645db58.h, ../snd_3a88c1cb87a9.h): each against
# the lifted code on states of the running game and changed ones, and whole callers through the hooks (test_snd.c); then
# that nobody reads the registers they leave alone (test_snd_poison.c). tools/edge_hooks.py apply comes first.
#   CAP=<dir> bash host/spu/edge_gowa/tests/run_snd.sh [trials a function]     (default 1000)
#   SEED=n   ONLY="12E00 13A00"   JOBS=n (default 2)   POISON=0
# CAP: the captured states, cap_<n>.bin, each some records of r0-r127 (as in ctx->gpr) and the local store, 264192 bytes;
# IDS_MP3 / IDS_MIX: which, and the pc each was taken at ("66:13BC0,...").
set -euo pipefail
HERE="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
ASC="$(cd "$HERE/../../../.." && pwd)"
: "${CAP:?the directory of the captured states}"
OUT="${OUT:-${TMPDIR:-/tmp}/gowa-snd-test}"; mkdir -p "$OUT"
IDS_MP3="${IDS_MP3:-66:13BC0,76:A900,77:CCD8,74:DFB8,73:13F00,65:15400,68:14080,72:F11C,71:14E40}"
IDS_MIX="${IDS_MIX:-88:C5A0,95:1B648,91:1B3D8,81:1A100,84:4F30,82:50D0,83:1F140,86:1F000,90:1A200,85:19340,96:4A78,87:19780,89:58C8}"
MP3_FN=(14380 14D80 1A000 1A100 14A80 14700 12838 13A00 13C80 14000 12E00 EE50 115F8 A900 8668)
MIX_FN=(19D00 1A080 19280 1A680 1A500 1EF80 1F080 19780 58C8 1A200 4F30 50D0 5268 4A78 12748 EE38 9C58 13AC0 9F20 10160 12BB0)
export MARCH="${MARCH:--march=znver2}"
b() { EXTRA="$1" bash "$HERE/rj_cc.sh" "$2" "$3" "$OUT/$4"; }
b '-DSND_MP3 -DCODEEND=0x22000 -DSTN="mp3"' jobmod_3a88c1cb87a9_e11A08 test_snd.c test_mp3
b '-DSND_MIX -DCODEEND=0x24000 -DSTN="mix"' jobmod_31107645db58_e16A80 test_snd.c test_mix
b '-DSND_MP3 -DSTN="mp3"' jobmod_3a88c1cb87a9_e11A08 test_snd_poison.c poison_mp3
b '-DSND_MIX -DSTN="mix"' jobmod_31107645db58_e16A80 test_snd_poison.c poison_mix
cd "$OUT"
N="${1:-1000}"; SEED="${SEED:-1}"; status=0; export CAP N SEED
one() { [ "$1" = mp3 ] && ids="$IDS_MP3" || ids="$IDS_MIX"; "./test_$1" "$CAP" "$ids" "$2" "$N" "$SEED"; }
export -f one; export IDS_MP3 IDS_MIX
list=(); for f in "${MP3_FN[@]}"; do list+=("mp3 $f"); done; for f in "${MIX_FN[@]}"; do list+=("mix $f"); done
for l in "${list[@]}"; do [ -z "${ONLY:-}" ] || [[ " $ONLY " == *" ${l#* } "* ]] || continue; echo "$l"; done |
    xargs -P "${JOBS:-2}" -L 1 bash -c 'one "$1" "$2"' _ || status=1
if [ "${POISON:-1}" != 0 ]; then
    ./poison_mp3 "$CAP" "$IDS_MP3" 300000 3 || status=1
    ./poison_mix "$CAP" "$IDS_MIX" 300000 3 || status=1
fi
exit $status
