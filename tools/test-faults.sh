#!/usr/bin/env bash
# NovaOS — fault-injection test suite (make test-faults).
# Builds one kernel per KTEST case and checks its serial output.
set -euo pipefail
cd "$(dirname "$0")/.."

# name | string that must appear on serial
CASES=(
    "int3|int3: execution continued after breakpoint"
    "divzero|CPU exception 0: Divide Error (#DE)"
    "ud|CPU exception 6: Invalid Opcode (#UD)"
    "pagefault|CR2 (fault address) = 0x00000000dead0000"
    "wx|protection violation, write access, kernel mode"
    "nx|protection violation, instruction fetch access, kernel mode"
    "panic|panic test requested"
    "smap|protection violation, read access, kernel mode"
    "smep|protection violation, instruction fetch access, kernel mode"
    "spawnrace|processes: spawn/exit/kill leak-free"
)

mkdir -p build/test-faults
fail=0
for c in "${CASES[@]}"; do
    name=${c%%|*}
    expect=${c#*|}
    make -s KTEST="$name" iso >/dev/null
    log="build/test-faults/$name.log"
    if TIMEOUT=30 tools/qemu-test.sh bios "build/novaos-ktest-$name.iso" \
            "build/test-faults/$name" "$expect" >"$log" 2>&1; then
        echo "PASS  $name"
    else
        echo "FAIL  $name  (see $log)"
        fail=1
    fi
done
exit $fail
