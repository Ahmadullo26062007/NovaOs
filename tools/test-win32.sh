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
[ -f build/apps/msvcrt.dll ] && M+=";$(type_cmd 'run wincrt.exe');wait wincrt: done"
[ -f build/apps/ucrtbase.dll ] && M+=";$(type_cmd 'run winucrt.exe');wait winucrt: atexit"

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
grep -q "winseh: FAILED" "$LOG" && { grep "winseh: FAILED" "$LOG" | sed 's/^/  /'; fail=1; }
grep -q "winthread: FAILED" "$LOG" && { grep "winthread: FAILED" "$LOG" | sed 's/^/  /'; fail=1; }
grep -q "windll: FAILED" "$LOG" && { grep "windll: FAILED" "$LOG" | sed 's/^/  /'; fail=1; }
grep -qF "W^X is BROKEN" "$LOG" && { echo "  FAIL: PE code was writable"; fail=1; }
[ $fail = 0 ] && echo "PASS: Win32 PE loader" || { echo "FAIL: Win32 PE loader"; exit 1; }
