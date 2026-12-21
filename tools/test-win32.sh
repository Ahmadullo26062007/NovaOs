#!/usr/bin/env bash
# NovaOS — Windows PE test (Phase 7.1): runs real PE32+ executables built
# with clang (MSVC target) + lld-link through the winrun loader.
set -euo pipefail
ISO=${1:?iso}
OUT=${2:-build/test-win32}

type_cmd() { local out="" c; for ((i = 0; i < ${#1}; i++)); do c=${1:i:1}
    case "$c" in " ") c=spc ;; ".") c=dot ;; esac; out+="sendkey $c;"; done; echo "${out}sendkey ret"; }

M="$(type_cmd 'run winhello.exe');wait 'winrun' exited with code"
M+=";$(type_cmd 'run winbad.exe');wait unsupported import"
M+=";$(type_cmd 'run winwx.exe');wait killed:"
M+=";$(type_cmd 'run winmsg.exe');wait MessageBoxA(;sleep 0.5;sendkey ret;wait MessageBoxA returned"

MON_CMDS="$M" SETTLE=0.5 tools/qemu-test.sh uefi "$ISO" "$OUT" "desktop started"

LOG="$OUT/serial-uefi.log"
fail=0
check() { if grep -qF -- "$1" "$LOG"; then echo "  ok: $1"; else echo "  MISSING: $1"; fail=1; fi; }
check "winrun: winhello.exe: 4 sections"
check "winrun: 1 relocations, 10 imports bound"
check "Hello from a Windows PE executable!"
check "Sleep(100) took 10"
check "HeapAlloc zeroed: yes"
check "counter = 42"
check "winrun: ExitProcess(7)"
check "unsupported import kernel32.dll!CreateFileA"
check "winwx: writing into my own .text section"
check "killed: Page Fault (#PF)"
check "winrun: MessageBoxA(\"NovaOS Win32\")"
check "winrun: MessageBoxA -> IDOK"
check "MessageBoxA returned 1"
check "closed 'NovaOS Win32'"
grep -qF "W^X is BROKEN" "$LOG" && { echo "  FAIL: PE code was writable"; fail=1; }
[ $fail = 0 ] && echo "PASS: Win32 PE loader" || { echo "FAIL: Win32 PE loader"; exit 1; }
