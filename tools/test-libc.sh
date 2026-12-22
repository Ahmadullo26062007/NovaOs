#!/usr/bin/env bash
# NovaOS — C library test: runs the mlibc program 'ctest' from the Terminal
# shell (4 CPUs, desktop) and checks its verdict on the serial log.
set -euo pipefail
ISO=${1:?iso}
OUT=${2:-build/test-libc}

k() { local w out=""; for w in "$@"; do out+="$(echo "$w" | sed 's/./& /g')spc "; done; echo "${out% spc } ret"; }
KEYS="$(k run ctest a1 b2) $(k ps)"

QEMU_EXTRA="-smp 4" KEYS="$KEYS" KEYS_EXPECT="'ctest' exited with code" SETTLE=6 \
    tools/qemu-test.sh uefi "$ISO" "$OUT" "desktop started"

LOG="$OUT/serial-uefi.log"
fail=0
check() {
    if grep -qF -- "$1" "$LOG"; then echo "  ok: $1"; else echo "  MISSING: $1"; fail=1; fi
}
check "ctest: argc=3 argv[0]=ctest argv[1]=a1"
check "ctest: all checks passed"
check "'ctest' exited with code 0"
if grep -q "ctest: FAILED\|SOME CHECKS FAILED" "$LOG"; then
    grep "ctest: FAILED\|SOME CHECKS" "$LOG" | sed 's/^/  /'; fail=1
fi
[ $fail = 0 ] && echo "PASS: libc" || { echo "FAIL: libc"; exit 1; }
