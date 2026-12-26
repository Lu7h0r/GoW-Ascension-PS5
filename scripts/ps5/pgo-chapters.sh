#!/usr/bin/env bash
# pgo-chapters.sh <secs> <chapter|sN ...>: with the instrumented title (GOWA_PGO=gen) installed, each scene (chapter-tour.sh's names) started
# from New Game, the counters set to zero at gameplay, <secs> of scripted fighting, the profile written on the console (/data/GOWA/pgo, one file
# a boot). Then pgo-fetch.py and pgo-merge.sh. For scenes that have a save of their own: pgo-record.py.
export MSYS_NO_PATHCONV=1; cd "$(dirname "${BASH_SOURCE[0]}")/../.." && : "${GOWA_PS5_HOST:?set GOWA_PS5_HOST to your PS5}"; S=$1; shift; O=logs/ps5/pgo/chapters; mkdir -p $O; L="timeout 60 py -3 scripts/gowa-lab.py $GOWA_PS5_HOST"
for c in "$@"; do
  TOUR_NOPLAY=1 bash scripts/ps5/chapter-tour.sh $O 1 $c | grep -v "^restart" | cut -c1-150
  $L "pgo reset" 2>&1 | tail -1 | cut -c1-120
  timeout $((S+60)) py -3 scripts/ps5/fight.py $S 11 "pgo$c" > $O/$c-play.txt 2>&1; tail -1 $O/$c-play.txt | cut -c1-140
  $L "pgo dump" 2>&1 | grep -a "wrote" | cut -c1-140
done
