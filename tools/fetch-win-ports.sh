#!/usr/bin/env bash
# NovaOS — fetches the sources of real open-source programs that are
# built for Windows with mingw-w64 and run on NovaOS (Phase 9.8):
#   Lua 5.4.7 (MIT)           -> third_party/lua-5.4.7
#   SQLite 3.47.2 (public domain, amalgamation) -> third_party/sqlite-3470200
# The archives are pinned by SHA-256. Nothing is changed in the sources.
set -euo pipefail
cd "$(dirname "$0")/.."
mkdir -p third_party/dl

fetch() {   # url sha256 file
    local url=$1 sum=$2 f=third_party/dl/$3
    if [ ! -f "$f" ] || ! echo "$sum  $f" | sha256sum -c --status; then
        curl -fsSL -o "$f.part" "$url"
        echo "$sum  $f.part" | sha256sum -c --status || { echo "checksum mismatch: $url" >&2; rm -f "$f.part"; exit 1; }
        mv "$f.part" "$f"
    fi
}

if [ ! -f third_party/lua-5.4.7/src/lua.c ]; then
    fetch https://www.lua.org/ftp/lua-5.4.7.tar.gz \
          9fbf5e28ef86c69858f6d3d34eccc32e911c1a28b4120ff3e84aaa70cfbf1e30 lua-5.4.7.tar.gz
    tar -xzf third_party/dl/lua-5.4.7.tar.gz -C third_party
fi
if [ ! -f third_party/sqlite-3470200/sqlite3.c ]; then
    fetch https://www.sqlite.org/2024/sqlite-amalgamation-3470200.zip \
          aa73d8748095808471deaa8e6f34aa700e37f2f787f4425744f53fdd15a89c40 sqlite-amalgamation-3470200.zip
    python3 -I -c 'import sys, zipfile; zipfile.ZipFile(sys.argv[1]).extractall(sys.argv[2])' \
        third_party/dl/sqlite-amalgamation-3470200.zip third_party
    mv third_party/sqlite-amalgamation-3470200 third_party/sqlite-3470200
fi
echo "win ports: lua-5.4.7, sqlite-3470200 ready"
