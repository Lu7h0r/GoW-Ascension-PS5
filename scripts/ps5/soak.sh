#!/usr/bin/env bash
# soak.sh <save root> <min draws> <minutes> <out dir>: one unbroken session of scripted play, a line a minute: fps, the thread
# library's pool, the heap, crash.log's size. The v01.01 crash came after 40 minutes in one session.
export MSYS_NO_PATHCONV=1; cd "$(dirname "${BASH_SOURCE[0]}")/../.." && : "${GOWA_PS5_HOST:?set GOWA_PS5_HOST to your PS5}"; SV=$1; MIN=$2; M=$3; O=$4; mkdir -p "$O"
FTP=ftp://$GOWA_PS5_HOST:2120/data/GOWA
bash scripts/ps5/boot-to.sh "$SV" "$MIN" soak 2>&1 | tail -1 | cut -c1-200
( timeout $((M*60+120)) py -3 scripts/ps5/fight.py $((M*60)) 11 soak > "$O/play.txt" 2>&1 ) &
P=$!
for ((i=1; i<=M; i++)); do
  sleep 57
  T=$(curl -s --max-time 20 -r -60000 "$FTP/logs/gowa.log" | tr -d '\0')
  echo "$i min $(date +%T) | $(tail -1 "$O/play.txt" | cut -c1-90) | pool $(grep -a "library's pool" <<< "$T" | tail -1 | awk '{print $6}') KiB | heap $(grep -aoE 'heap [0-9]+ MiB mapped' <<< "$T" | tail -1) | crash.log $(curl -s --max-time 10 $FTP/ | awk '/crash.log/{print $5}')"
  kill -0 $P 2>/dev/null || { echo "the scripted play ended"; break; }
done
wait $P
curl -s --max-time 120 "$FTP/logs/gowa.log" -o "$O/gowa.log"; ls -la "$O/gowa.log" | awk '{print $5}'
