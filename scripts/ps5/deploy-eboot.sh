#!/usr/bin/env bash
# deploy-eboot.sh <ps5-vXXXX>: closes the game and replaces only the title's eboot.bin (the rest of the title as it is), reads it back and compares.
export MSYS_NO_PATHCONV=1; cd "$(dirname "${BASH_SOURCE[0]}")/../.." && : "${GOWA_PS5_HOST:?set GOWA_PS5_HOST to your PS5}"; V=$1; F=ftp://$GOWA_PS5_HOST:2120/data/homebrew/PPSA98200/eboot.bin; L=out/$V/PPSA98200/eboot.bin
py -3 scripts/ps5/gowa-remote.py kill 2>&1 | tail -1
curl -s --max-time 200 -T "$L" "$F" || { echo "upload failed"; exit 1; }
curl -s --max-time 200 "$F" -o logs/rb.bin; cmp logs/rb.bin "$L" && echo "eboot readback identical ($V, $(stat -c %s "$L") bytes)"; rm -f logs/rb.bin
