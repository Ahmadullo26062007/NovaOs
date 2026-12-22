#!/usr/bin/env bash
# NovaOS — builds a static mlibc for NovaOS.
#   tools/build-mlibc.sh   ->  build/sysroot/{include,lib}
# mlibc is fetched into third_party/mlibc at a pinned commit; the NovaOS
# port (ports/mlibc/nova) is copied in as sysdeps/nova. The ABI headers
# are mlibc's Linux ones (symlinks taken from sysdeps/demo): the NovaOS
# kernel uses Linux values for errno, open/mmap flags and seek modes.
set -euo pipefail
cd "$(dirname "$0")/.."
ROOT=$PWD
SRC=third_party/mlibc
COMMIT=eb300eba3bd2b60ee7c3476a577b819f961189f5   # mlibc master, 2026-12-20
OUT=$ROOT/build/mlibc
SYSROOT=$ROOT/build/sysroot

if [ ! -d "$SRC/.git" ] || [ "$(git -C "$SRC" rev-parse HEAD 2>/dev/null)" != "$COMMIT" ]; then
    rm -rf "$SRC"
    git init -q "$SRC"
    git -C "$SRC" fetch -q --depth=1 https://github.com/managarm/mlibc.git "$COMMIT"
    git -C "$SRC" checkout -q FETCH_HEAD
fi

# --- sysdeps/nova = demo's header layout + our sources ---
rm -rf "$SRC/sysdeps/nova"
mkdir -p "$SRC/sysdeps/nova/include"
cp -a "$SRC/sysdeps/demo/include/abi-bits" "$SRC/sysdeps/nova/include/"
ln -sf ../../../../abis/linux/ioctls.h "$SRC/sysdeps/nova/include/abi-bits/ioctls.h"
cp -a ports/mlibc/nova/. "$SRC/sysdeps/nova/"
# The install list of the ABI headers is taken from the demo port (+ ioctls.h).
python3 - "$SRC/sysdeps/demo/meson.build" "$SRC/sysdeps/nova/meson.build" <<'PY'
import re, sys
demo, nova = sys.argv[1], sys.argv[2]
d = open(demo).read()
m = re.search(r"# ANCHOR: abi-includes\n(.*?)# ANCHOR_END: abi-includes", d, re.S)
assert m, "abi-includes block not found in the demo port"
anchor = "\t\t'include/abi-bits/errno.h',\n"
assert anchor in m.group(1)
open(nova, "a").write("\n" + m.group(1).replace(anchor, anchor + "\t\t'include/abi-bits/ioctls.h',\n", 1))
PY
# mlibc master is C++23. clang 18 cannot compile its freestanding headers
# (constexpr defaulted operator=, CTAD for alias templates), so the host
# GCC 13 builds it (see cross-nova.ini). GCC 13 lacks only "deducing this"
# (P0847, GCC 14); its three uses are rewritten into equivalent C++20.
python3 ports/mlibc/gcc13-compat.py "$SRC"
# --- register the system in the top-level meson.build (idempotent) ---
if ! grep -q "host_machine.system() == 'nova'" "$SRC/meson.build"; then
    python3 - "$SRC/meson.build" <<'PY'
import sys
p = sys.argv[1]
s = open(p).read()
anchor = "# ANCHOR: demo-sysdeps\nelif host_machine.system() == 'demo'"
assert anchor in s
s = s.replace(anchor, "elif host_machine.system() == 'nova'\n\tsubdir('sysdeps/nova')\n" + anchor, 1)
open(p, "w").write(s)
PY
fi

rm -rf "$OUT"
meson setup "$OUT" "$SRC" --cross-file ports/mlibc/cross-nova.ini \
    --prefix="$SYSROOT" --libdir=lib -Ddefault_library=static --buildtype=release \
    -Dbuild_tests=false >"$ROOT/build/mlibc-setup.log" 2>&1 || { tail -30 "$ROOT/build/mlibc-setup.log"; exit 1; }
ninja -C "$OUT" >"$ROOT/build/mlibc-build.log" 2>&1 || { grep -E "error|FAILED" "$ROOT/build/mlibc-build.log" | head -30; exit 1; }
rm -rf "$SYSROOT"
ninja -C "$OUT" install >/dev/null
echo "mlibc: $(ls "$SYSROOT/lib" | tr '\n' ' ')"
