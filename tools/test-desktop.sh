#!/usr/bin/env bash
# NovaOS — desktop interaction test driven through the QEMU monitor.
#
# Cursor starts at the screen centre (640, 400) on a 1280x800 screen.
#  1. drag the Terminal by its title bar from (300, 52) by (+100, +60)
#  2. click the System Monitor close button at (1187, 73)
#  3. open the start menu (48, 782) and click "About NovaOS" (100, 686)
#  4. click the Terminal taskbar button (182, 782) to focus it again
#  5. click the About taskbar button (352, 782) twice: raise, then minimise
#     (focus falls back to the Terminal)
#  6. type "mem" + Enter: it must reach the shell in the Terminal
set -euo pipefail
ISO=${1:?iso}
OUT=${2:-build/test-gui}

MON="mouse_move -340 -348;mouse_button 1;mouse_move 100 60;mouse_button 0"
MON+=";mouse_move 787 -39;mouse_button 1;mouse_button 0"
MON+=";mouse_move -1139 709;mouse_button 1;mouse_button 0"
MON+=";mouse_move 52 -96;mouse_button 1;mouse_button 0"
MON+=";mouse_move 82 96;mouse_button 1;mouse_button 0"
MON+=";mouse_move 170 0;mouse_button 1;mouse_button 0;mouse_button 1;mouse_button 0"

QEMU_EXTRA="-device qemu-xhci,id=xhci -device usb-kbd,bus=xhci.0 -device usb-mouse,bus=xhci.0" \
MON_CMDS="$MON" KEYS="m e m ret" KEYS_EXPECT="command: 'mem'" SETTLE=1 \
    tools/qemu-test.sh uefi "$ISO" "$OUT" "desktop started"

LOG="$OUT/serial-uefi.log"
fail=0
for want in "moved 'Terminal' to (140, 100)" \
            "closed 'System Monitor'" \
            "[menu  ] 'About NovaOS'" \
            "created 'About NovaOS'" \
            "minimized 'About NovaOS'"; do
    if grep -qF "$want" "$LOG"; then
        echo "  ok: $want"
    else
        echo "  MISSING: $want"
        fail=1
    fi
done
# The last focus change must be back to the Terminal.
last_focus=$(grep -F "focus '" "$LOG" | tail -1)
if [[ "$last_focus" == *"focus 'Terminal'"* ]]; then
    echo "  ok: Terminal focused again"
else
    echo "  MISSING: final focus on Terminal (got: $last_focus)"
    fail=1
fi
[ $fail = 0 ] && echo "PASS: desktop interaction" || { echo "FAIL: desktop interaction"; exit 1; }
