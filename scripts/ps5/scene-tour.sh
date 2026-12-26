#!/usr/bin/env bash
# scene-tour.sh <version|-> <out dir> [NAME=VALUE ...]: (installs the version,) boots into the third area (the gate), the town (the courtyard), the heavy hall and the bull fight one after the
# other, walks or fights there for a minute and keeps a picture, the speed, new crash.log bytes and suspicious log lines of each: a new build's first round
export MSYS_NO_PATHCONV=1; cd "$(dirname "${BASH_SOURCE[0]}")/../.." && : "${GOWA_PS5_HOST:?set GOWA_PS5_HOST to your PS5}"; V=$1; O=$2; shift 2; mkdir -p $O
[ "$V" = - ] || bash scripts/ps5/deploy-verify.sh $V 2>&1 | grep "readback\|cmp"
crash() { curl -s --max-time 15 ftp://$GOWA_PS5_HOST:2120/data/GOWA/ | grep crash.log | awk '{print $5}'; }
one() { local n=$1 sv=$2 min=$3; shift 3; local c0=$(crash)
  echo "== $n $(date +%T)"; bash scripts/ps5/boot-to.sh "$sv" $min tour "${EV[@]}" 2>&1 | grep "^==\|did not" | cut -c1-220
  if [ $n = fight ]; then timeout 90 py -3 scripts/ps5/fight.py 50 5 tour 2>&1 | tail -1 | cut -c1-160; py -3 scripts/gowa-lab.py "$GOWA_PS5_HOST" shot > /dev/null 2>&1
    local f=$(ls -t logs/shots/*_screen.png | head -1); py -3 -c "from PIL import Image; import sys; Image.open(sys.argv[1]).convert('RGB').resize((1120,630)).save(sys.argv[2],quality=88)" "$f" $O/$n.jpg
  else timeout 150 py -3 scripts/ps5/long-walk.py tour "$@" 2>&1 | grep push | awk '{print $3,$4,$5,$6}' | tr '\n' ' '; echo; py -3 -c "from PIL import Image; import sys; Image.open('logs/shots/walk_tour.png').convert('RGB').save(sys.argv[1],quality=88)" $O/$n.jpg; fi
  curl -s --max-time 60 ftp://$GOWA_PS5_HOST:2120/data/GOWA/logs/gowa.log -o $O/$n.log
  echo "   crash.log $c0 -> $(crash); log $(wc -l < $O/$n.log) lines; suspicious: $(grep -ci 'bad0bad0\|fdad\|unhandled\|null call\|\[exc\]\|assert' $O/$n.log)"; }
EV=("$@")
one third "/data/GOWA/benchgate" 900 128,0,20 0,64,8 128,255,14 255,128,8
one town /data/GOWA/benchsave 1200 128,0,20 255,64,8 128,255,14 0,128,8
one heavy /data/GOWA/benchsave2 500 128,0,20 0,64,8 128,255,14 255,128,8
one fight /data/GOWA/benchsave3 1000
