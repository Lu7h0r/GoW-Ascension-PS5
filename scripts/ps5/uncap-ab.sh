#!/usr/bin/env bash
# uncap-ab.sh <version|-> "<boot env NAME=VALUE ...>" <place f|r> <secs> "<A>|<B>[|seed]" ...: (installs the version,) boots into the bull fight, lifts the cap and the
# display sync (lab: cap 0, sw vsync 0), holds the placement and runs fight-tr.py for each pair. Above 60 fps a gain shows in the frame time itself.
export MSYS_NO_PATHCONV=1; cd "$(dirname "${BASH_SOURCE[0]}")/../.." && : "${GOWA_PS5_HOST:?set GOWA_PS5_HOST to your PS5}"; V=$1; EV=$2; PL=$3; SEC=$4; shift 4; L="timeout 12 py -3 scripts/gowa-lab.py "$GOWA_PS5_HOST""
[ "$V" = - ] || bash scripts/ps5/deploy-verify.sh $V 2>&1 | grep "readback\|cmp"
bash scripts/ps5/boot-to.sh ${SAVE:-/data/GOWA/benchsave3} 1000 uncap-ab $EV | cut -c1-200 | tail -1
$L cap 0 | tail -1; $L sw vsync 0 | grep -o "vsync.*" | tail -1; $L place $PL | tail -1 | cut -c1-60; sleep 3; $L stats | grep "now:" | cut -c1-90
for t in "$@"; do IFS='|' read -r A B S <<< "$t"; timeout $((SEC+30)) py -3 scripts/ps5/fight-tr.py $SEC "$A" "$B" ${S:-1} 600; done
$L stats | grep "now:" | cut -c1-90; $L sw vsync 1 > /dev/null; $L cap 60 | tail -1
curl -s --max-time 15 ftp://$GOWA_PS5_HOST:2120/data/GOWA/ | grep crash.log | awk '{print "crash.log", $5}'
