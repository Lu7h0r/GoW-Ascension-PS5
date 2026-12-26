#!/usr/bin/env bash
# fresh-console.sh <tag> <save root> <min draws> <play secs> <out dir> [NAME=VALUE ...]: a run as on a console that never ran the
# game: empty shader caches (its own folders under /data/GOWA/bench-fresh-<tag>, the real caches untouched), scripted play, then how
# many shaders came from the pack and how many were compiled, and the long frames. For the same scene with another pack:
# GOWA_SHADER_PACK=/data/GOWA/<file>. Delete /data/GOWA/bench-fresh-* afterwards (fresh-clean.py).
export MSYS_NO_PATHCONV=1; cd "$(dirname "${BASH_SOURCE[0]}")/../.." && : "${GOWA_PS5_HOST:?set GOWA_PS5_HOST to your PS5}"; T=$1; SV=$2; MIN=$3; S=$4; O=$5; shift 5; mkdir -p "$O"
F=/data/GOWA/bench-fresh-$T
py -3 - "$F" <<'P'
import ftplib,sys
f=ftplib.FTP(); f.connect(__import__('os').environ['GOWA_PS5_HOST'],2120,20); f.login(); d=sys.argv[1]
if d.split('/')[-1] in [x.split('/')[-1] for x in f.nlst('/data/GOWA')]: sys.exit(d+' is there already: another tag')
for x in (d,d+'/sc',d+'/dc',d+'/mesa'): f.mkd(x)
P
[ $? = 0 ] || exit 1
bash scripts/ps5/boot-to.sh "$SV" "$MIN" "fresh-$T" RSX_SHADER_CACHE_DIR=$F/sc GOWA_D3DCOMPILE_DIR=$F/dc MESA_SHADER_CACHE_DIR=$F/mesa "$@" | cut -c1-220
timeout $((S+60)) py -3 scripts/ps5/fight.py "$S" 7 "fresh-$T" > "$O/$T-play.txt" 2>&1; tail -1 "$O/$T-play.txt" | cut -c1-120
curl -s --max-time 60 ftp://$GOWA_PS5_HOST:2120/data/GOWA/logs/gowa.log -o "$O/$T.log"
py -3 scripts/ps5/fresh-report.py "$O/$T.log"
