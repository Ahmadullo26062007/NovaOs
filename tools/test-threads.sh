#!/usr/bin/env bash
# NovaOS — Phase 8.2 test: mmap family, threads, futex, TLS, guard pages and
# killing multi-threaded processes (2 CPUs, desktop).
set -euo pipefail
ISO=${1:?iso}
OUT=${2:-build/test-threads}
K() { local out="" c; for ((i = 0; i < ${#1}; i++)); do c=${1:i:1}; [ "$c" = " " ] && c=spc; out+="sendkey $c;"; done; echo "${out}sendkey ret"; }
M="$(K 'run threadtest');wait 'threadtest' exited"
M+=";$(K 'run memfault');wait 'memfault' gone"
M+=";$(K 'run guard');wait 'guard' gone"
M+=";$(K 'run threadhang');wait threadhang: ready;$(K 'ps');sleep 0.5"
M+=";$(K 'killall threadhang');wait 'threadhang' gone;sleep 0.3"
M+=";$(K 'run racecopy');wait 'racecopy' gone"
M+=";$(K 'run tlbtest');wait 'tlbtest' gone"
QEMU_EXTRA="-smp 4" MON_CMDS="$M" KEYS="p s ret" KEYS_EXPECT="command: 'ps'" SETTLE=0.3 \
    tools/qemu-test.sh uefi "$ISO" "$OUT" "desktop started"

LOG="$OUT/serial-uefi.log"
fail=0
check() { if grep -qF -- "$1" "$LOG"; then echo "  ok: $1"; else echo "  MISSING: $1"; fail=1; fi; }
check "threadtest: all checks passed"
check "threadtest: counter=400000"
check "memfault: writing to a read-only page"
check "memfault] killed: Page Fault (#PF)"
check "guard] killed: Page Fault (#PF)"
check "threadhang: ready (4 threads)"
check "blocked       0  threadhang"
check "killing pid"
check "'threadhang' gone, resources freed"
check "racecopy: survived"
check "threads ran on 4 CPU(s)"
check "tlbtest: reader on CPU"
if grep -qE "tlbtest: 0 reads after access was revoked|tlbtest\] killed: Page Fault" "$LOG"; then
    echo "  ok: TLB shootdown (reader stopped at once)"
else echo "  MISSING: tlbtest verdict"; fail=1; fi
grep -qF "KERNEL PANIC" "$LOG" && { echo "  FAIL: kernel panic"; fail=1; }
grep -qE "BROKEN|FAILED|STALE" "$LOG" && { echo "  FAIL: a check reported BROKEN/FAILED"; fail=1; }
# The last ps must not list any test process.
if sed -n '/killall threadhang/,$p' "$LOG" | sed -n '/command: .ps./,$p' | grep -qE "threadhang|guard|memfault"; then
    echo "  FAIL: leftover threads after kill"; fail=1
else
    echo "  ok: no leftover threads"
fi
[ $fail = 0 ] && echo "PASS: threads / mmap / futex" || { echo "FAIL: threads / mmap / futex"; exit 1; }
