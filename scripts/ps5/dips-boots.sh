#!/usr/bin/env bash
# dips-boots.sh <version> <seed> ...: installs the version, then one boot a seed into the bull fight: 75 s of scripted fight each, dip-trace.py's last line, the governor's moves
export MSYS_NO_PATHCONV=1; cd "$(dirname "${BASH_SOURCE[0]}")/../.." && : "${GOWA_PS5_HOST:?set GOWA_PS5_HOST to your PS5}"; V=$1; shift
[ -n "$KEEP" ] || bash scripts/ps5/deploy-verify.sh $V 2>&1 | grep "readback\|contentV\|cmp"
for s in "$@"; do bash scripts/ps5/boot-to.sh /data/GOWA/benchsave3 1000 $V-$s > /dev/null 2>&1; timeout 110 py -3 scripts/ps5/dip-trace.py ${SECS:-75} $s logs/ps5/v101/dips-$V 57 3 | cut -c1-230; py -3 scripts/gowa-lab.py "$GOWA_PS5_HOST" place | tail -1 | grep -o "place.*order\|place.*first\|[0-9]* moves.*"; done
curl -s --max-time 15 ftp://$GOWA_PS5_HOST:2120/data/GOWA/ | grep crash.log | awk '{print "crash.log", $5}'
