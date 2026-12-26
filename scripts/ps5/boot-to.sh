#!/usr/bin/env bash
# boot-to.sh <save root, e.g. /data/GOWA/benchsave3> <min draws> <name> [NAME=VALUE ...]: start the title, X into the save, wait for play
# (trophies go to their own folder: so a scripted chapter earns nothing in your own list)
export MSYS_NO_PATHCONV=1; cd "$(dirname "${BASH_SOURCE[0]}")/../.." && : "${GOWA_PS5_HOST:?set GOWA_PS5_HOST to your PS5}"; SV=$1; MIN=$2; N=$3; shift 3; E=(); for e in "$@"; do E+=(--env "$e"); done
timeout 200 py -3 scripts/ps5/gowa-remote.py bench --seconds 5 --min-draws "$MIN" --name "$N" --press-to 60 --env "PS3_SAVEDATA_ROOT=$SV" --env "PS3_TROPHY_DIR=/data/GOWA/bench-trophies" "${E[@]}" 2>&1 | grep "^==\|did not\|restart"
