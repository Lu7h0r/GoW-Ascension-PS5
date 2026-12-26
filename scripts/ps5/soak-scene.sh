#!/usr/bin/env bash
# soak-scene.sh <scene> <minutes> <out dir>: as soak.sh, but from a chapter or fight (chapter-tour.sh's names), with the texture cache's memory in the
# minute's line (LD_TEX_MISS_STATS): resources that are shared and never given back would show as heaps that only grow.
export MSYS_NO_PATHCONV=1; cd "$(dirname "${BASH_SOURCE[0]}")/../.." && : "${GOWA_PS5_HOST:?set GOWA_PS5_HOST to your PS5}"; C=$1; M=$2; O=$3; mkdir -p "$O"; FTP=ftp://$GOWA_PS5_HOST:2120/data/GOWA
TOUR_NOPLAY=1 TOUR_ENV="LD_TEX_MISS_STATS=1 $TOUR_ENV" bash scripts/ps5/chapter-tour.sh "$O" 1 "$C" | tail -1 | cut -c1-160
( timeout $((M*60+120)) py -3 scripts/ps5/fight.py $((M*60)) 11 soak > "$O/play.txt" 2>&1 ) &
P=$!
for ((i=1; i<=M; i++)); do
  sleep 57; T=$(curl -s --max-time 20 -r -90000 "$FTP/logs/gowa.log" | tr -d '\0')
  echo "$i min $(date +%T) | $(tail -1 "$O/play.txt" | cut -c1-70) | $(grep -aoE 'library.s pool[^,;]*' <<< "$T" | tail -1 | cut -c1-60) | $(grep -aoE 'heap [0-9]+ MiB mapped' <<< "$T" | tail -1) | textures $(grep -aoE '[0-9]+ heap\(s\), [0-9.]+ of [0-9.]+ MB' <<< "$T" | tail -1) | crash.log $(curl -s --max-time 10 $FTP/ | awk '/crash.log/{print $5}')"
  kill -0 $P 2>/dev/null || { echo "the scripted play ended"; break; }
done
wait $P; curl -s --max-time 120 "$FTP/logs/gowa.log" -o "$O/gowa.log"; ls -la "$O/gowa.log" | awk '{print $5}'
