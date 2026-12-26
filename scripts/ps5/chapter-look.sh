#!/usr/bin/env bash
# chapter-look.sh <out dir> <secs> <chapter> [chapter ...]: starts each chapter (as chapter-tour.sh), plays it with scripted input and records two 1 s
# frame timelines (trace-report.py) and the hot-spot profile (symbolize-profile.py) of that play. TOUR_ENV="NAME=VALUE ..." as there.
export MSYS_NO_PATHCONV=1; cd "$(dirname "${BASH_SOURCE[0]}")/../.." && : "${GOWA_PS5_HOST:?set GOWA_PS5_HOST to your PS5}"; O=$1; S=$2; shift 2; mkdir -p "$O"; IP=$GOWA_PS5_HOST; FTP=ftp://$IP:2120/data/GOWA
for c in "$@"; do
  echo "=== $c $(date +%T)"; TOUR_NOPLAY=1 bash scripts/ps5/chapter-tour.sh "$O" 1 "$c" | grep -v "^===" | head -4
  timeout $((S+40)) py -3 scripts/ps5/fight.py "$S" 7 "look$c" > "$O/look$c.txt" 2>&1 &
  sleep 3; for i in 0 1; do timeout 12 py -3 scripts/gowa-lab.py $IP trace 1000 > /dev/null; curl -s --max-time 20 $FTP/trace.bin -o "$O/tr$c-$i.bin"; done
  N=$(curl -s --max-time 8 -I $FTP/profile.log | grep -i length | tr -dc 0-9); timeout 12 py -3 scripts/gowa-lab.py $IP profile on | tail -1 | cut -c1-100
  wait; timeout 12 py -3 scripts/gowa-lab.py $IP profile off | tail -1 | cut -c1-100
  curl -s --max-time 60 -r ${N:-0}- $FTP/profile.log -o "$O/profile$c.log"; tail -1 "$O/look$c.txt" | cut -c1-160; ls -la "$O"/profile$c.log "$O"/tr$c-*.bin | awk '{print $5,$9}'
done
