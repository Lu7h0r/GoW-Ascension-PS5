#!/usr/bin/env bash
# ab-list.sh <secs> <place r|f> "<A cmds>|<B cmds>" ...: paired on/off tests of the lab's switches in the running game (lab-ab.py), one after the other
export MSYS_NO_PATHCONV=1; cd "$(dirname "${BASH_SOURCE[0]}")/../.." && : "${GOWA_PS5_HOST:?set GOWA_PS5_HOST to your PS5}"; N=$1; PL=$2; shift 2
py -3 scripts/gowa-lab.py "$GOWA_PS5_HOST" place $PL | tail -1 | cut -c1-200
for p in "$@"; do printf "%-52s " "$p"; timeout $((N+40)) py -3 scripts/ps5/lab-ab.py $N "${p%%|*}" "${p##*|}" 2>&1 | tail -1; done
