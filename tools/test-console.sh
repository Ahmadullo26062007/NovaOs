#!/usr/bin/env bash
# NovaOS — console input test (Phase 9.9).
#   1. mgcon.exe (mingw) started with "exec": fgets, ReadFile, echo off,
#      _getch, ReadConsoleInput, end of file with Ctrl+Z;
#      the same program with "run" (background) reads end of file;
#   2. the interactive Lua 5.4 and SQLite 3 shells, driven from the
#      keyboard; Ctrl+C stops a program stuck in a loop.
set -euo pipefail
ISO=${1:?iso}
OUT=${2:-build/test-console}
mkdir -p "$OUT"

if [ ! -f build/apps/mgcon.exe ] || [ ! -f build/apps/msvcrt.dll ]; then
    echo "  SKIP: mgcon.exe / msvcrt.dll not built (mingw-w64, Wine)"
    exit 0
fi
PORTS=0
[ -f build/apps/lua.exe ] && [ -f build/apps/sqlite3.exe ] && PORTS=1

# Text -> QEMU monitor "sendkey" commands (US layout).
keys() { local out="" c k; for ((i = 0; i < ${#1}; i++)); do c=${1:i:1}
    case "$c" in
        " ") k=spc ;; ".") k=dot ;; "/") k=slash ;; "-") k=minus ;; "=") k=equal ;;
        ",") k=comma ;; ";") k=semicolon ;; "'") k=apostrophe ;; "*") k=shift-8 ;;
        "(") k=shift-9 ;; ")") k=shift-0 ;; ":") k=shift-semicolon ;; "_") k=shift-minus ;;
        "+") k=shift-equal ;; '"') k=shift-apostrophe ;; "#") k=shift-3 ;;
        "|") k=shift-backslash ;;
        [A-Z]) k="shift-$(echo "$c" | tr A-Z a-z)" ;;
        *) k=$c ;;
    esac; out+="sendkey $k;"; done; echo "${out%;}"; }
line() { echo "$(keys "$1");sendkey ret"; }

M="$(line 'exec mgcon.exe');wait mgcon: > type a line"
M+=";$(keys 'hello novz');sendkey backspace;$(line 'a');wait mgcon: > type a line for ReadFile"
M+=";$(line 'abc');wait mgcon: > type the secret"
M+=";$(line 's3cr3t');wait mgcon: > press x, Up"
M+=";sendkey x;sendkey up;wait mgcon: > press Shift+Q"
M+=";sendkey shift-q;sendkey ctrl-a;wait mgcon: > type lines"
M+=";$(line 'one');$(line 'two');$(line 'three');sendkey ctrl-z;sendkey ret;wait mgcon: all;sleep 0.5"
M+=";$(line 'run mgcon.exe bg');wait mgcon: background;waitn 2 'winrun' exited;sleep 0.5"
if [ $PORTS = 1 ]; then
    M+=";$(line 'exec lua.exe');wait Lua 5.4.7;sleep 0.3"
    M+=";$(line 'print(6*7)');sleep 0.3"
    M+=";$(line "x = 'nova' .. 'os'");sleep 0.3"
    M+=";$(line 'print(x:upper(), #x)');sleep 0.3"
    M+=";$(line 'for i = 1, 3 do');$(line "io.write(i, ';')");$(line 'end');sleep 0.3"
    M+=";$(line 'print()');sleep 0.3"
    M+=";sendkey ctrl-z;sendkey ret;waitn 3 'winrun' exited;sleep 0.5"
    M+=";$(line 'exec lua.exe');waitn 2 Lua 5.4.7;sleep 0.3"
    M+=";$(line 'while true do end');sleep 1;sendkey ctrl-c;wait killing pid;sleep 0.8"
    M+=";$(line 'exec sqlite3.exe');wait SQLite version;sleep 0.3"
    M+=";$(line 'select 6*7;');sleep 0.3"
    M+=";$(line 'create table t(a);');sleep 0.3"
    M+=";$(line 'insert into t values (1),(2),(39);');sleep 0.3"
    M+=";$(line "select 'sum=' || sum(a) from t;");sleep 0.3"
    M+=";$(line '.quit');waitn 4 'winrun' exited;sleep 0.5"
fi
M+=";$(line 'uptime');sleep 0.5"

MON_CMDS="$M" SETTLE=0.5 TIMEOUT=${TIMEOUT:-60} tools/qemu-test.sh uefi "$ISO" "$OUT"

LOG="$OUT/serial-uefi.log"
fail=0
check() { if grep -qF -- "$1" "$LOG"; then echo "  ok: $1"; else echo "  MISSING: $1"; fail=1; fi; }
check "mgcon: ok: stdin is a console"
check "mgcon: ok: fgets: \"hello nova\""
check "mgcon: ok: ReadFile: \"abc\\r\\n\""
check "mgcon: secret reversed = t3rc3s"
check "mgcon: ok: echo off: secret read"
check "mgcon: ok: _getch: 'x', then Up"
check "mgcon: ok: GetNumberOfConsoleInputEvents / Peek / Read: 2 events"
check "mgcon: ok: ReadConsoleInput: Shift+Q"
check "mgcon: ok: ReadConsoleInput: Ctrl+A"
check "mgcon: ok: the events were consumed"
check "mgcon: ok: end of file after"
check "mgcon: all 10 checks passed"
check "mgcon: background: fgets = end of file, 0 input events"
grep -q "mgcon: FAILED" "$LOG" && { grep "mgcon: FAILED" "$LOG" | sed 's/^/  /'; fail=1; }
# Echo was off: the typed secret itself must never reach the console.
if grep -q "s3cr3t" "$LOG"; then echo "  FAIL: the secret was echoed"; fail=1; else echo "  ok: the secret was not echoed"; fi
if [ $PORTS = 1 ]; then
    check "> print(6*7)"
    check "42"
    check "NOVAOS	6"
    check "1;2;3;"
    check "> while true do end"
    check "^C"
    check "sqlite> select 6*7;"
    check "sum=42"
fi
check "uptime: "
grep -q "unsupported import" "$LOG" && { grep "unsupported import" "$LOG" | sort -u | sed 's/^/  note: /'; }
[ $fail = 0 ] && echo "PASS: console input" || { echo "FAIL: console input"; exit 1; }
