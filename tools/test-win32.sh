#!/usr/bin/env bash
# NovaOS — Windows PE test (Phase 7.1, 8.5, 9.1): runs real PE32+ executables
# built with clang (MSVC target) + lld-link through the winrun loader, with
# the NovaOS ntdll.dll / kernel32.dll and a test DLL loaded as PE DLLs.
set -euo pipefail
ISO=${1:?iso}
OUT=${2:-build/test-win32}

type_cmd() { local out="" c; for ((i = 0; i < ${#1}; i++)); do c=${1:i:1}
    case "$c" in " ") c=spc ;; ".") c=dot ;; esac; out+="sendkey $c;"; done; echo "${out}sendkey ret"; }

M="$(type_cmd 'run winhello.exe');wait 'winrun' exited with code"
M+=";$(type_cmd 'run winbad.exe');wait unsupported import"
M+=";$(type_cmd 'run winwx.exe');wait unhandled exception"
M+=";$(type_cmd 'run winmsg.exe');wait MessageBoxA(;sleep 0.5;sendkey ret;wait MessageBoxA returned"
M+=";$(type_cmd 'run windll.exe');wait checks passed,"
M+=";$(type_cmd 'run winthread.exe');wait winthread: finished"
M+=";$(type_cmd 'run winseh.exe');wait exited with code -1073741819"
# GUI (9.2): wait for the timer, focus + press the button by keyboard,
# take a screenshot while the window is up, open/close a message box, quit.
M+=";$(type_cmd 'run wingui.exe');wait wingui: timer x3"
M+=";sendkey b;sleep 0.3;sendkey spc;wait wingui: button clicked"
M+=";sleep 0.5;screendump $OUT/wingui.ppm;sleep 0.5"
M+=";sendkey m;wait MessageBoxA(\"wingui\");sleep 0.5;sendkey ret;wait message box returned"
M+=";sendkey q;wait wingui: message loop ended"
# 9.3: EDIT controls and menus, by key presses (arrows, Home/End, Delete, F10).
M+=";$(type_cmd 'run winedit.exe');wait winedit: ready;sleep 0.3"
M+=";sendkey n;sendkey o;sendkey v;sendkey a;sendkey spc;sendkey 9;sendkey left;sendkey left"
M+=";sendkey x;sendkey home;sendkey minus;sendkey end;sendkey backspace;sendkey left;sendkey delete"
M+=";wait winedit: edit1 ="
M+=";sendkey a;sendkey b;sendkey ret;sendkey c;sendkey d;sendkey up;sendkey left;sendkey x"
M+=";sendkey down;sendkey end;sendkey e;wait winedit: edit2 ="
M+=";sendkey f10;wait winedit: popup 0;sleep 0.3;screendump $OUT/winedit.ppm;sendkey ret;wait menu: Hello"
M+=";sendkey f10;sendkey right;sendkey down;sendkey ret;wait menu: Check"
M+=";sendkey f10;sendkey left;sendkey ret;wait menu: About"
M+=";sendkey f10;sendkey esc;sleep 0.3;sendkey f10;sendkey down;sendkey ret;wait winedit: done"
# 9.4: string table, RCDATA and a modal dialog from a template, by keyboard.
M+=";$(type_cmd 'run windlg.exe');wait windlg: dialog init;sleep 0.3"
M+=";sendkey end;sendkey o;sendkey s;sendkey tab;sendkey 3;sendkey 3;sendkey tab;sendkey spc"
M+=";sleep 0.4;screendump $OUT/windlg.ppm;sendkey ret;wait opening dialog 2;wait windlg: dialog init"
M+=";sleep 0.3;sendkey esc;wait windlg: done"
# 9.6: Ctrl/Alt/Shift: accelerators, Alt+letter menus and dialog mnemonics,
# Shift+Tab, GetKeyState, Alt+F4.
M+=";$(type_cmd 'run winaccel.exe');wait winaccel: ready;sleep 0.3"
M+=";sendkey ctrl-n;wait accelerator: New;sendkey ctrl-shift-s;wait accelerator: SaveAs"
M+=";sendkey f5;wait accelerator: Refresh;sendkey ctrl-d;sleep 0.3;sendkey ctrl-k;wait K down"
M+=";sendkey alt-q;wait accelerator: AltQ;sendkey shift-a;sendkey b;sleep 0.3"
M+=";sendkey alt-f;wait winaccel: popup 0;sleep 0.3;screendump $OUT/winaccel.ppm;sendkey n;wait winaccel: menu: New"
M+=";sendkey alt-e;wait winaccel: popup 1;sendkey o;wait options dialog open;sleep 0.3"
M+=";sendkey a;sendkey b;sendkey tab;sendkey 7;sendkey shift-tab;sendkey c;sendkey alt-v"
M+=";sendkey alt-a;sendkey 1;sleep 0.3;screendump $OUT/winaccel-dlg.ppm;sendkey ret;wait options returned"
M+=";sendkey alt-f4;wait winaccel: done"
[ -f build/apps/msvcrt.dll ] && M+=";$(type_cmd 'run wincrt.exe');wait wincrt: done"
[ -f build/apps/ucrtbase.dll ] && M+=";$(type_cmd 'run winucrt.exe');wait winucrt: atexit"
# 9.5: programs built with the mingw-w64 GCC toolchain (only if it was there).
MINGW=0
[ -f build/apps/mgcrt.exe ] && [ -f build/apps/msvcrt.dll ] && MINGW=1
if [ $MINGW = 1 ]; then
    M+=";$(type_cmd 'run mgcrt.exe alpha 42');wait mgcrt: all;wait 'winrun' exited"
    M+=";$(type_cmd 'run mgcpp.exe');wait mgcpp: all;wait 'winrun' exited"
    M+=";$(type_cmd 'run mggui.exe');wait mggui: ready;sleep 0.3;sendkey spc;wait clicks: 1"
    M+=";sendkey spc;wait clicks: 2;sleep 0.3;screendump $OUT/mggui.ppm"
    M+=";sendkey f10;sleep 0.3;sendkey ret;wait mggui: message loop ended"
fi

QEMU_EXTRA="-smp 4" MON_CMDS="$M" SETTLE=0.5 tools/qemu-test.sh uefi "$ISO" "$OUT" "desktop started"

LOG="$OUT/serial-uefi.log"
fail=0
check() { if grep -qF -- "$1" "$LOG"; then echo "  ok: $1"; else echo "  MISSING: $1"; fail=1; fi; }
check "winrun: winhello.exe: "
check "winrun: ntdll.dll: "
check "winrun: loaded ntdll.dll, 0 imports bound"
check "winrun: loaded kernel32.dll, "
check "winrun: DllMain(kernel32.dll, PROCESS_ATTACH) -> 1"
check "winrun: 10 imports bound; starting at RVA"
check "Hello from a Windows PE executable!"
check "Sleep(100) took 10"
check "HeapAlloc zeroed: yes"
check "counter = 42"
check "'winrun' exited with code 7"
check "winbad: calling CreateNamedPipeA"
check "unsupported import kernel32.dll!CreateNamedPipeA called"
check "winwx: writing into my own .text section"
check "ntdll: unhandled exception 0xc0000005 (access violation) at "
check ", writing 0x"
check "user32: MessageBoxA(\"NovaOS Win32\")"
check "user32: MessageBoxA -> IDOK"
check "MessageBoxA returned"
check "winrun: entry returned 0"   # winmsg: 0 only if MessageBoxA returned IDOK (1)
check "closed 'NovaOS Win32'"
check "winrun: loaded user32.dll"
check "winrun: loaded gdi32.dll"
check "winrun: wintest.dll: "
check "(preferred 0x180000000), 1 relocations"
check "winrun: loaded wintest.dll"
check "winrun: DllMain(wintest.dll, PROCESS_ATTACH) -> 1"
check "winrun: cannot find missing.dll"
check "windll: all checks passed"
check "winrun: PEB, TEB and process heap ready"
check "winrun: winthread.exe: implicit TLS, 96 bytes, index 0"
check "winrun: winthread.exe: TLS callback"
check "winthread: all checks passed"
check "winseh: all checks passed"
check "winseh: finished"
if [ -f build/apps/msvcrt.dll ]; then          # Wine's C runtime (from the host)
    check "winrun: DllMain(msvcrt.dll, PROCESS_ATTACH) -> 1"
    check "wincrt: hello from msvcrt.dll printf"
    check "wincrt: all checks passed"
    grep -q "wincrt: FAILED" "$LOG" && { grep "wincrt: FAILED" "$LOG" | sed 's/^/  /'; fail=1; }
else
    echo "  skip: wincrt.exe (Wine's msvcrt.dll is not installed on this host)"
fi
if [ -f build/apps/ucrtbase.dll ]; then        # Wine's UCRT through API-set names
    check "winrun: loaded ucrtbase.dll"
    check "winucrt: hello from ucrtbase.dll"
    check "winucrt: all checks passed"
    check "winucrt: atexit handler ran"
    grep -q "winucrt: FAILED" "$LOG" && { grep "winucrt: FAILED" "$LOG" | sed 's/^/  /'; fail=1; }
else
    echo "  skip: winucrt.exe (Wine's ucrtbase.dll is not installed on this host)"
fi
check "wingui: created button and label"
check "wingui: painted, GetPixel ok"
check "wingui: timer x3"
check "wingui: button clicked"
check "user32: MessageBoxA(\"wingui\")"
check "wingui: message box returned IDOK"
check "wingui: message loop ended, clicks=1, quit code 7"
check "closed 'wingui'"
# The GDI drawing must really be on the screen: count the test colours.
if [ -f "$OUT/wingui.ppm" ] && python3 - "$OUT/wingui.ppm" <<'PY'
import sys
d = open(sys.argv[1], 'rb').read()
parts = d.split(b'\n', 3)
w, h = map(int, parts[1].split())
px = parts[3]
def count(rgb):
    c = bytes(rgb)
    return sum(1 for i in range(0, w * h * 3, 3) if px[i:i + 3] == c)
green, pink, blue = count((13, 171, 57)), count((220, 40, 160)), count((30, 60, 200))
print(f"  screenshot: green {green}, pink {pink}, blue {blue} pixels")
sys.exit(0 if green > 12000 and pink > 12000 and blue > 300 else 1)
PY
then echo "  ok: wingui's GDI drawing is on the screen"; else echo "  MISSING: wingui drawing on screen"; fail=1; fi
check "winedit: ready"
check "winedit: edit1 = -novax"
check "winedit: edit2 = axb\\r\\ncde"
check "winedit: popup 0"
check "winedit: menu: Hello"
check "winedit: popup 1"
check "winedit: menu: Check"
check "winedit: popup 2"
check "winedit: menu: About"
check "winedit: menu: Exit"
check "winedit: done"
grep -q "must not happen" "$LOG" && { echo "  FAIL: a grayed menu item was chosen"; fail=1; }
if [ -f "$OUT/winedit.ppm" ] && python3 - "$OUT/winedit.ppm" <<'PY'
import sys
d = open(sys.argv[1], 'rb').read()
parts = d.split(b'\n', 3)
w, h = map(int, parts[1].split())
px = parts[3]
hl = sum(1 for i in range(0, w * h * 3, 3) if px[i:i + 3] == bytes((0x91, 0xC9, 0xF7)))
print(f"  screenshot: {hl} pixels of the highlighted menu item")
sys.exit(0 if hl > 1000 else 1)
PY
then echo "  ok: the open menu is on the screen"; else echo "  MISSING: open menu on screen"; fail=1; fi
for want in "LoadStringA(1)" "LoadStringA(17), second block" "missing string -> 0" \
            "LoadStringW pointer form" "FindResource/LoadResource/SizeofResource (RCDATA)" \
            "missing resource -> ERROR_RESOURCE_NAME_NOT_FOUND" "DialogBoxParamA returned EndDialog's value" \
            "WM_INITDIALOG lParam" "name field (typed after SetDlgItemText)" "GetDlgItemInt = 33" \
            "check box toggled with space" "Esc -> IDCANCEL"; do
    check "windlg: ok: $want"
done
grep -q "windlg: FAILED" "$LOG" && { grep "windlg: FAILED" "$LOG" | sed 's/^/  /'; fail=1; }
check "[wm    ] created 'NovaOS dialog' at"
for want in "ready, menu from class: yes" "accelerator: New" "accelerator: SaveAs" \
            "accelerator: Refresh" "K down, GetKeyState: ctrl yes, shift no, alt no" \
            "accelerator: AltQ" "popup 0" "menu: New" "popup 1" "menu: Options" \
            "options dialog open" "options: name=abc" "options: age=71" "options: verbose=1" \
            "options returned 1" "WM_CLOSE (Alt+F4)" "typed: Ab" "stray control characters: 0" \
            "grayed command ran: 0" "done"; do
    check "winaccel: $want"
done
if [ -f "$OUT/winaccel.ppm" ] && python3 - "$OUT/winaccel.ppm" <<'PY'
import sys
d = open(sys.argv[1], 'rb').read()
parts = d.split(b'\n', 3)
w, h = map(int, parts[1].split())
px = parts[3]
hl = sum(1 for i in range(0, w * h * 3, 3) if px[i:i + 3] == bytes((0x91, 0xC9, 0xF7)))
print(f"  screenshot: {hl} pixels of winaccel's highlighted menu item")
sys.exit(0 if hl > 1000 else 1)
PY
then echo "  ok: winaccel's Alt+F menu is on the screen"; else echo "  MISSING: winaccel menu on screen"; fail=1; fi
if [ $MINGW = 1 ]; then
    check "mgcrt: built by mingw-w64 GCC"
    check "mgcrt: ok: argc = 3, argv[1] = alpha, argv[2] = 42"
    check "mgcrt: ok: pseudo relocations (_sys_nerr)"
    check "mgcrt: ok: condition variables: consumed sum = 20100"
    check "mgcrt: ok: 3 threads: event + semaphore + recursive mutex"
    check "mgcrt: all 27 checks passed"
    grep -q "mgcrt: FAILED" "$LOG" && { grep "mgcrt: FAILED" "$LOG" | sed 's/^/  /'; fail=1; }
    check "mgcpp: built by mingw-w64 g++"
    check "mgcpp: ok: caught ParseError(\"not a number: forty\"), 6 destructors ran"
    check "mgcpp: all 9 checks passed"
    grep -q "mgcpp: FAILED" "$LOG" && { grep "mgcpp: FAILED" "$LOG" | sed 's/^/  /'; fail=1; }
    check "mggui: ready (1)"
    check "mggui: button -> edit says \"clicks: 2\""
    check "mggui: File > Exit (2 clicks)"
    check "mggui: message loop ended, exit code 2"
    check "'winrun' exited with code 2"
    if [ -f "$OUT/mggui.ppm" ] && python3 - "$OUT/mggui.ppm" <<'PY'
import sys
d = open(sys.argv[1], 'rb').read()
parts = d.split(b'\n', 3)
w, h = map(int, parts[1].split())
px = parts[3]
def count(rgb):
    c = bytes(rgb)
    return sum(1 for i in range(0, w * h * 3, 3) if px[i:i + 3] == c)
teal, yellow = count((16, 128, 128)), count((250, 200, 30))
print(f"  screenshot: teal {teal}, yellow {yellow} pixels")
sys.exit(0 if teal > 25000 and yellow > 500 else 1)
PY
    then echo "  ok: mggui's drawing is on the screen"; else echo "  MISSING: mggui drawing on screen"; fail=1; fi
else
    echo "  skip: mingw programs (x86_64-w64-mingw32-gcc or Wine's msvcrt.dll not installed)"
fi
grep -q "winseh: FAILED" "$LOG" && { grep "winseh: FAILED" "$LOG" | sed 's/^/  /'; fail=1; }
grep -q "winthread: FAILED" "$LOG" && { grep "winthread: FAILED" "$LOG" | sed 's/^/  /'; fail=1; }
grep -q "windll: FAILED" "$LOG" && { grep "windll: FAILED" "$LOG" | sed 's/^/  /'; fail=1; }
grep -qF "W^X is BROKEN" "$LOG" && { echo "  FAIL: PE code was writable"; fail=1; }
# 9.7: list box, combo boxes, scroll bars, double click — a second boot
# with a USB mouse, winlist.exe as the first window (it opens at the first
# cascade position, so the clicks below hit known client coordinates:
# client origin = screen (121, 107)).
OUT2="$OUT/controls"
M="$(type_cmd 'run winlist.exe');wait winlist: ready;sleep 0.3"
M+=";mouse_move -2000 -2000;sleep 0.2;mouse_move 593 399;sleep 0.2;mouse_button 1;mouse_button 0;wait window scroll bar pos 1"
M+=";mouse_move 0 -92;sleep 0.2;mouse_button 1;mouse_button 0;wait window scroll bar pos 11"
M+=";mouse_move 0 -142;sleep 0.2;mouse_button 1;sleep 0.1;mouse_move 0 90;sleep 0.2;mouse_button 0;wait THUMBPOSITION"
M+=";mouse_move -412 -112;sleep 0.2;mouse_button 1;mouse_button 0;mouse_button 1;mouse_button 0;wait pick dialog open;sleep 0.3"
M+=";sendkey down;sendkey down;sendkey tab;sendkey down;sendkey down;sendkey down;sendkey ret;wait dialog returned"
M+=";sleep 0.3;mouse_move 205 -14;sleep 0.2;mouse_button 1;mouse_button 0;wait combo dropdown;sleep 0.3"
M+=";mouse_move 0 70;sleep 0.2;mouse_button 1;mouse_button 0;wait combo -> "
M+=";sendkey shift-tab;sendkey down;sendkey end;sendkey m;wait mango"
M+=";sendkey tab;sendkey up;sendkey f4;sendkey down;sleep 0.3;screendump $OUT2/winlist.ppm;sendkey ret;wait selendok"
M+=";sendkey alt-down;sendkey esc;wait selendcancel"
M+=";sendkey tab;sendkey x;sendkey y;sendkey down;wait edit combo selected"
M+=";sendkey tab;sendkey right;sendkey end;wait control pos 50;sendkey q;wait winlist: done"
QEMU_EXTRA="-smp 4 -device qemu-xhci,id=xhci -device usb-kbd,bus=xhci.0 -device usb-mouse,bus=xhci.0" \
MON_CMDS="$M" SETTLE=0.5 tools/qemu-test.sh uefi "$ISO" "$OUT2" "desktop started"
LOG="$OUT2/serial-uefi.log"
for want in "sorted list: first apple" "sorted list: last plum" "item data of index 3: 333" \
            "find exact 'melon': 8" "window scroll bar LINEDOWN" "window scroll bar pos 1" \
            "window scroll bar PAGEDOWN" "window scroll bar pos 11" "window scroll bar THUMBPOSITION" \
            "list selchange -> banana, index 1" "list double click -> banana, index 1" \
            "pick: list -> green, index 1" "pick: combo -> blue, index 2" "dialog returned 1" \
            "combo dropdown" "combo selendok" "combo -> huge, index 3" \
            "list selchange -> plum, index 11" "list selchange -> mango, index 7" \
            "combo -> large, index 2" "combo selendcancel" "edit combo text: xy" \
            "edit combo selected: alpha" "scroll bar control LINEDOWN" "scroll bar control pos 1" \
            "scroll bar control BOTTOM" "scroll bar control pos 50" "done"; do
    check "winlist: $want"
done
if [ -f "$OUT2/winlist.ppm" ] && python3 - "$OUT2/winlist.ppm" <<'PY'
import sys
d = open(sys.argv[1], 'rb').read()
parts = d.split(b'\n', 3)
w, h = map(int, parts[1].split())
px = parts[3]
hl = sum(1 for i in range(0, w * h * 3, 3) if px[i:i + 3] == bytes((0x00, 0x78, 0xD7)))
print(f"  screenshot: {hl} pixels of selected list items")
sys.exit(0 if hl > 2000 else 1)
PY
then echo "  ok: winlist's open combo list is on the screen"; else echo "  MISSING: winlist list on screen"; fail=1; fi
[ $fail = 0 ] && echo "PASS: Win32 PE loader" || { echo "FAIL: Win32 PE loader"; exit 1; }
