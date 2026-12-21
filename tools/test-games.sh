#!/usr/bin/env bash
# NovaOS — window API test with the SDK programs (mandel, snake).
#  1. "run mandel": window at (120, 80), client area at (121, 107)
#  2. click in the middle of the image -> zoom x2
#  3. click its close button (587, 93) -> EV_CLOSE -> program exits
#  4. "run snake", steer with s a w d, pause/resume, quit with q
set -euo pipefail
ISO=${1:?iso}
OUT=${2:-build/test-games}

type_cmd() { local out="" c; for ((i = 0; i < ${#1}; i++)); do c=${1:i:1}; [ "$c" = " " ] && c=spc; out+="sendkey $c;"; done; echo "${out}sendkey ret"; }

M="$(type_cmd 'run mandel');wait mandel: rendered"
M+=";mouse_move -279 -113;mouse_button 1;mouse_button 0;wait zoom x2"
M+=";mouse_move 226 -194;mouse_button 1;mouse_button 0;wait mandel: bye;sleep 0.5"
M+=";$(type_cmd 'run snake');wait snake: started"
M+=";sendkey s;sleep 0.4;sendkey a;sleep 0.4;sendkey w;sleep 0.4;sendkey d;sleep 0.4"
M+=";sendkey p;sleep 0.3;sendkey p;sleep 0.6;sendkey q;wait snake: bye;sleep 0.5"

QEMU_EXTRA="-smp 2 -device qemu-xhci,id=xhci -device usb-kbd,bus=xhci.0 -device usb-mouse,bus=xhci.0" \
MON_CMDS="$M" KEYS="p s ret" KEYS_EXPECT="command: 'ps'" SETTLE=1 \
    tools/qemu-test.sh uefi "$ISO" "$OUT" "desktop started"

LOG="$OUT/serial-uefi.log"
fail=0
check() { if grep -qF -- "$1" "$LOG"; then echo "  ok: $1"; else echo "  MISSING: $1"; fail=1; fi; }
check "mandel: rendered 480x360 at zoom x1"
check "mandel: rendered 480x360 at zoom x2"
check "mandel: bye"
check "closed 'Mandelbrot'"
check "'mandel' exited with code 0"
check "snake: started"
check "snake: direction s"
check "snake: direction a"
check "snake: direction w"
check "snake: direction d"
check "snake: bye"
check "closed 'Snake'"
check "'snake' exited with code 0"
# After both games, ps must show no leftover processes.
if sed -n '/command: .ps./,$p' "$LOG" | grep -qE "mandel|snake"; then
    echo "  FAIL: a game process is still listed by ps"; fail=1
else
    echo "  ok: no leftover game processes"
fi
[ $fail = 0 ] && echo "PASS: games / window API" || { echo "FAIL: games / window API"; exit 1; }
