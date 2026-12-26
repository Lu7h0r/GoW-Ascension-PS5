# bootlog.sh <tag> <save root> <seconds in play> [NAME=VALUE ...]: boot, X into the save, stand there, fetch the log
export MSYS_NO_PATHCONV=1; cd "$(dirname "${BASH_SOURCE[0]}")/../.." && : "${GOWA_PS5_HOST:?set GOWA_PS5_HOST to your PS5}"; T=$1; SV=$2; N=$3; shift 3; E=(); for e in "$@"; do E+=(--env "$e"); done
py -3 scripts/ps5/gowa-remote.py bench --seconds $N --min-draws ${MIN:-1400} --name v99-$T --press-to 60 --env "PS3_SAVEDATA_ROOT=$SV" "${E[@]}" 2>&1 | grep "^==\|did not"
curl -s --max-time 60 ftp://$GOWA_PS5_HOST:2120/data/GOWA/logs/gowa.log -o logs/ps5/v99/$T.log; ls -la logs/ps5/v99/$T.log
