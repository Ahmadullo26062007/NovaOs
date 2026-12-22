#!/usr/bin/env bash
# NovaOS — common controls test (Phase 9.11): mgexplore.exe (mingw-w64,
# real <commctrl.h>) on NovaOS's comctl32.dll, with a FAT disk to browse.
#   1. its self test (control messages), 2. keyboard: tree view and list
#   view navigation, 3. USB mouse: toolbar buttons, column headers, a
#   double click, a tree [+] button; screenshots are checked on the host.
# The window is the first one opened: its client area starts at (121,107).
set -euo pipefail
ISO=${1:?iso}
OUT=${2:-build/test-comctl}
mkdir -p "$OUT"
if [ ! -f build/apps/mgexplore.exe ] || [ ! -f build/apps/comctl32.dll ] || [ ! -f build/apps/msvcrt.dll ]; then
    echo "  SKIP: mgexplore.exe / comctl32.dll / msvcrt.dll not built"
    exit 0
fi
IMG="$OUT/fat.img"
tools/mk-fat-image.sh "$IMG" build/apps/hello.elf build/apps/winhello.exe >/dev/null

type_cmd() { local out="" c; for ((i = 0; i < ${#1}; i++)); do c=${1:i:1}
    case "$c" in " ") c=spc ;; ".") c=dot ;; esac; out+="sendkey $c;"; done; echo "${out}sendkey ret"; }
# Mouse: absolute screen positions from relative moves (the pointer starts
# at the top-left corner after a big move up-left). These append to M
# directly: in a $(...) subshell the position would not be remembered.
MX=0; MY=0
click() { M+=";mouse_move $(($1 - MX)) $(($2 - MY));sleep 0.2;mouse_button 1;mouse_button 0"
          MX=$1; MY=$2; }

M="$(type_cmd 'run mgexplore.exe');wait mgexplore: ready;sleep 0.5"
# Keyboard (the tree has the focus, C:\disk0 is selected).
M+=";sendkey right;wait expanded C:\\disk0"
M+=";sendkey down;wait folder C:\\disk0\\DOCS"
M+=";sendkey left;waitn 2 (keyboard);sleep 0.3"
M+=";sendkey tab;wait focus: list;sendkey end;wait selected: winhello.exe"
M+=";sendkey home;wait selected: DOCS;sendkey ret;wait open folder DOCS;sleep 0.3"
M+=";screendump $OUT/docs.ppm"
# Mouse.
M+=";mouse_move -3000 -3000;sleep 0.2"
click 136 128; M+=";wait toolbar: Up;sleep 0.3"
click 588 160; M+=";wait sorted by column 1 (up)"
click 588 160; M+=";wait sorted by column 1 (down);sleep 0.3"
click 261 128; M+=";wait toolbar: Details off;sleep 0.5"
M+=";screendump $OUT/sorted.ppm"
click 400 197; M+=";mouse_button 1;mouse_button 0;wait open file"
click 151 178; M+=";wait expanded C:\\apps;sleep 0.5"
M+=";sendkey alt-f4;wait mgexplore: done"

QEMU_EXTRA="-drive id=fat,file=$IMG,format=raw,if=none -device ide-hd,drive=fat,bus=ide.4
    -device qemu-xhci,id=xhci -device usb-kbd,bus=xhci.0 -device usb-mouse,bus=xhci.0" \
MON_CMDS="$M" SETTLE=0.5 tools/qemu-test.sh uefi "$ISO" "$OUT" "mounted fat32 on /disk0"

LOG="$OUT/serial-uefi.log"
fail=0
check() { if grep -qF -- "$1" "$LOG"; then echo "  ok: $1"; else echo "  MISSING: $1"; fail=1; fi; }
check "mgexplore: all 15 checks passed"
check "mgexplore: ready"
check "mgexplore: expanded C:\\disk0: 1 subfolder(s)"
check "mgexplore: folder C:\\disk0\\DOCS, 1 item(s) (keyboard)"
check "mgexplore: folder C:\\disk0, 5 item(s) (keyboard)"
check "mgexplore: focus: list"
check "mgexplore: selected: winhello.exe"
check "mgexplore: selected: DOCS"
check "mgexplore: open folder DOCS"
check "mgexplore: folder C:\\disk0\\DOCS, 1 item(s) (program)"
check "mgexplore: toolbar: Up"
check "mgexplore: folder C:\\disk0, 5 item(s) (program)"
check "mgexplore: sorted by column 1 (up): first DOCS, last hello.elf"
check "mgexplore: sorted by column 1 (down): first DOCS, last README.TXT"
check "mgexplore: toolbar: Details off"
check "mgexplore: double click on item 1"
check "mgexplore: open file hello.elf (51976 bytes)"
check "mgexplore: expanded C:\\apps: 0 subfolder(s)"
check "mgexplore: done"
grep -q "mgexplore: FAILED" "$LOG" && { grep "mgexplore: FAILED" "$LOG" | sed 's/^/  /'; fail=1; }
grep -q "unsupported import" "$LOG" && { grep "unsupported import" "$LOG" | sort -u | sed 's/^/  /'; fail=1; }

# The screenshots: the list view after "Details off" has no Type column
# (no header text there), the toolbar shows its bitmaps.
for f in docs sorted; do
    [ -f "$OUT/$f.ppm" ] && python3 tools/ppm2png.py "$OUT/$f.ppm" "$OUT/$f.png" && rm -f "$OUT/$f.ppm"
done
if python3 -I - "$OUT/sorted.png" <<'PY'
import sys, zlib, struct
def png(path):
    d = open(path, "rb").read()
    w, h = struct.unpack(">II", d[16:24])
    raw, i = b"", 8
    while i < len(d):
        n, t = struct.unpack(">I4s", d[i:i + 8])
        if t == b"IDAT":
            raw += d[i + 8:i + 8 + n]
        i += 12 + n
    raw = zlib.decompress(raw)
    rows, stride, prev = [], w * 3 + 1, bytes(w * 3)
    for y in range(h):
        f, line = raw[y * stride], bytearray(raw[y * stride + 1:(y + 1) * stride])
        for x in range(len(line)):
            a = line[x - 3] if x >= 3 else 0
            b, c = prev[x], prev[x - 3] if x >= 3 else 0
            p = a + b - c
            pr = a if abs(p - a) <= abs(p - b) and abs(p - a) <= abs(p - c) else b if abs(p - b) <= abs(p - c) else c
            line[x] = (line[x] + [0, a, b, (a + b) // 2, pr][f]) & 255
        rows.append(bytes(line)); prev = line
    return lambda x, y: tuple(rows[y][x * 3:x * 3 + 3])
px = png(sys.argv[1])
green = sum(1 for y in range(110, 128) for x in range(124, 150) if px(x, y) == (0, 140, 0))
folder = sum(1 for y in range(172, 188) for x in range(325, 342) if px(x, y) == (240, 200, 60))
type_hdr = sum(1 for y in range(152, 168) for x in range(640, 700) if px(x, y) == (0, 0, 0))
print(f"  screen: Up arrow {green} px, folder icon {folder} px, Type header text {type_hdr} px")
sys.exit(0 if green > 20 and folder > 50 and type_hdr == 0 else 1)
PY
then echo "  ok: screenshot shows the toolbar bitmap, the folder icon and no Type column"
else echo "  MISSING: expected pixels in sorted.png"; fail=1; fi

[ $fail = 0 ] && echo "PASS: common controls" || { echo "FAIL: common controls"; exit 1; }
