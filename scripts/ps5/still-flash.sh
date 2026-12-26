#!/usr/bin/env bash
# still-flash.sh <out dir> <secs> <scene> "<NAME=VALUE ...>" ["<NAME=VALUE ...>" ...]: a scene (chapter-tour.sh's names) started once for each
# setting and left alone with the flash catcher on: with nothing pressed, what shows for a frame or two and is gone again is a fault or an effect
# of the game's own. Prints the catcher's lines a second for each setting and makes a sheet of the worst frames (flash-top.py).
export MSYS_NO_PATHCONV=1; cd "$(dirname "${BASH_SOURCE[0]}")/../.." && : "${GOWA_PS5_HOST:?set GOWA_PS5_HOST to your PS5}"; O=$1; S=$2; C=$3; shift 3; k=0
for e in "$@"; do
  D="$O/$C-$k"; mkdir -p "$D"; TOUR_NOPLAY=1 TOUR_ENV="$e" bash scripts/ps5/chapter-tour.sh "$D" 1 "$C" | grep -v "^===" | head -3 | cut -c1-150
  timeout 10 py -3 scripts/gowa-lab.py $GOWA_PS5_HOST sw flash ${LEVEL:-12} | tail -1 | cut -c1-80
  curl -s --max-time 60 ftp://$GOWA_PS5_HOST:2120/data/GOWA/logs/gowa.log -o "$D/a.log"; sleep "$S"
  curl -s --max-time 60 ftp://$GOWA_PS5_HOST:2120/data/GOWA/logs/gowa.log -o "$D/b.log"
  tail -c +$(($(stat -c %s "$D/a.log")+1)) "$D/b.log" > "$D/still.log"
  echo "== $C [$e]: $(grep -ac '^\[flash\] frame' "$D/still.log") odd frames in $S s"; py -3 scripts/ps5/flash-top.py "$D/still.log" "$D" 7 | cut -c1-210
  k=$((k+1))
done
