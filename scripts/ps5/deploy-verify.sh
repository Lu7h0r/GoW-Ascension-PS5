#!/usr/bin/env bash
# deploy.sh <version dir>: close the game, install, read the eboot back and compare
export MSYS_NO_PATHCONV=1
cd "$(dirname "${BASH_SOURCE[0]}")/../.." && : "${GOWA_PS5_HOST:?set GOWA_PS5_HOST to your PS5}"; V=$1
py -3 scripts/ps5/gowa-remote.py kill 2>&1 | tail -1
py -3 scripts/ps5/ftp-deploy.py out/$V/PPSA98200 "$GOWA_PS5_HOST" 2120 2>&1 | tail -2
curl -s --max-time 420 "ftp://$GOWA_PS5_HOST:2120/data/homebrew/PPSA98200/eboot.bin" -o logs/rb.bin
cmp logs/rb.bin out/$V/PPSA98200/eboot.bin && echo "readback identical ($V)"; rm -f logs/rb.bin
S=shaders/d3dcompile.pack   # v01.02: 167 MiB, read back as well
curl -s --max-time 420 "ftp://$GOWA_PS5_HOST:2120/data/homebrew/PPSA98200/$S" -o logs/rb.bin
cmp logs/rb.bin out/$V/PPSA98200/$S && echo "shader pack readback identical"; rm -f logs/rb.bin
curl -s "ftp://$GOWA_PS5_HOST:2120/data/homebrew/PPSA98200/sce_sys/param.json" | grep -o '"contentVersion"[^,]*'
