#!/usr/bin/env bash
# NovaOS — userspace test: runs the SDK programs from the Terminal shell and
# checks system calls, isolation, preemption and kill (4 CPUs, desktop).
set -euo pipefail
ISO=${1:?iso}
OUT=${2:-build/test-user}

k() { local w out=""; for w in "$@"; do out+="$(echo "$w" | sed 's/./& /g')spc "; done; echo "${out% spc } ret"; }
KEYS="$(k run fputest) $(k run fputest) $(k run hello) $(k run badptr) $(k run crash) $(k run peek) $(k run spin) $(k uptime) $(k run counter) $(k ps)"

QEMU_EXTRA="-smp 4" KEYS="$KEYS" KEYS_EXPECT="counter[" SETTLE=4 \
    tools/qemu-test.sh uefi "$ISO" "$OUT" "desktop started"

LOG="$OUT/serial-uefi.log"
fail=0
check() {
    if grep -qF -- "$1" "$LOG"; then echo "  ok: $1"; else echo "  MISSING: $1"; fail=1; fi
}
check "Hello from userspace! I am pid"
check "badptr: all rejected correctly"
check "] killed: Page Fault (#PF) at rip"
check "address 0x0"
check "address 0xffffffff80001000"
check "spin["
check "command: 'uptime'"
check "counter[" 
check "'counter' exited with code 5"
n_ok=$(grep -c "fputest\[[0-9]*\]: OK" "$LOG" || true)
if [ "$n_ok" = 2 ]; then echo "  ok: two concurrent fputest runs exact (FPU state saved)"; else echo "  MISSING: 2 x fputest OK (got $n_ok)"; fail=1; fi
grep -qF "WRONG after" "$LOG" && { echo "  FAIL: FPU state corrupted"; fail=1; }
grep -qF "isolation is BROKEN" "$LOG" && { echo "  FAIL: peek read kernel memory"; fail=1; }
grep -qF "must never appear" "$LOG" && { echo "  FAIL: crash survived"; fail=1; }

# Preemption: the shell answered 'uptime' while spin (3 s, never yields) ran.
up=$(grep -n "command: 'uptime'" "$LOG" | head -1 | cut -d: -f1)
fin=$(grep -n "spin\[[0-9]*\]: finished" "$LOG" | head -1 | cut -d: -f1)
if [ -n "$up" ] && [ -n "$fin" ] && [ "$up" -lt "$fin" ]; then
    echo "  ok: shell responsive while spin was running"
else
    echo "  MISSING: shell answered before spin finished"; fail=1
fi
[ $fail = 0 ] && echo "PASS: userspace" || { echo "FAIL: userspace"; exit 1; }
