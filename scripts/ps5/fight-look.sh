#!/usr/bin/env bash
# fight-look.sh <version|-> <out dir> [NAME=VALUE ...]: one boot into the bull fight, cap and display sync off, scripted fighting: three 1 s timelines (tr0..2.bin), then 40 s of the sampling profiler (profile.log, only this stretch)
export MSYS_NO_PATHCONV=1; cd "$(dirname "${BASH_SOURCE[0]}")/../.." && : "${GOWA_PS5_HOST:?set GOWA_PS5_HOST to your PS5}"; V=$1; O=$2; shift 2; L="timeout 12 py -3 scripts/gowa-lab.py "$GOWA_PS5_HOST""; mkdir -p $O
[ "$V" = - ] || bash scripts/ps5/deploy-verify.sh $V 2>&1 | grep "readback\|cmp"
bash scripts/ps5/boot-to.sh ${SAVE:-/data/GOWA/benchsave3} 1000 look "$@" | cut -c1-200 | tail -1
$L cap 0 | tail -1; $L sw vsync 0 | grep -o "vsync.*" | tail -1; $L place r | tail -1 | cut -c1-40
timeout 90 py -3 scripts/ps5/fight.py 72 5 look > $O/fight.txt 2>&1 &
sleep 8; for i in 0 1 2; do timeout 12 py -3 scripts/gowa-lab.py "$GOWA_PS5_HOST" trace 1000 > /dev/null; curl -s --max-time 20 ftp://$GOWA_PS5_HOST:2120/data/GOWA/trace.bin -o $O/tr$i.bin; sleep 3; done
N=$(curl -s --max-time 8 -I ftp://$GOWA_PS5_HOST:2120/data/GOWA/profile.log | grep -i length | tr -dc 0-9); $L profile on | tail -1; sleep 41; $L profile off | tail -1; wait
curl -s --max-time 60 -r ${N:-0}- ftp://$GOWA_PS5_HOST:2120/data/GOWA/profile.log -o $O/profile.log; ls -la $O | awk '{print $5,$9}'; tail -3 $O/fight.txt | cut -c1-200
$L sw vsync 1 > /dev/null; $L cap 60 | tail -1
