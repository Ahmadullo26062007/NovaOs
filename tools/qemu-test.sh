#!/usr/bin/env bash
# NovaOS — headless QEMU boot test.
#
#   tools/qemu-test.sh <bios|uefi> <image> <out-dir> [expect-string]
#
# Optional environment:
#   KEYS="h i ret"        QEMU key names typed after boot (via the monitor),
#   KEYS_EXPECT="..."     string that must then appear on serial,
#   MON_LOG=file          append the monitor's replies (e.g. "info registers") to file
#   SETTLE=1              seconds to wait before the screenshot,
#   QEMU_EXTRA="..."      extra QEMU arguments (devices, disks),
#   MON_CMDS="a;b"        QEMU monitor commands run (in order, ';'-separated)
#                         once the shell is up, before KEYS (mouse_move,
#                         sendkey, device_add, ...). Pseudo-commands:
#                         "sleep N", "wait TEXT" (until TEXT is on serial) and
#                         "waitn N TEXT" (until TEXT is on N lines of serial),
#   EXPECT_EXIT=1         after the keys, QEMU must terminate on its own
#                         (guest power-off; reboot also exits via -no-reboot).
#
# <image> is an ISO, or (UEFI only) a directory exposed as a read-only FAT
# drive — handy when xorriso is not installed yet.
#
# The script boots the image without a window, waits until the expected
# string appears on the serial port, takes a screenshot of the framebuffer
# (PNG) via the QEMU monitor and shuts QEMU down. Exit code 0 = pass.
set -euo pipefail

MODE=${1:?mode (bios|uefi)}
IMAGE=${2:?image}
OUT=${3:?output dir}
EXPECT=${4:-Welcome to NovaOS!}
TIMEOUT=${TIMEOUT:-30}

QEMU=${QEMU:-qemu-system-x86_64}
OVMF_CODE=${OVMF_CODE:-/usr/share/OVMF/OVMF_CODE_4M.fd}
OVMF_VARS=${OVMF_VARS:-/usr/share/OVMF/OVMF_VARS_4M.fd}
HERE=$(cd "$(dirname "$0")" && pwd)

mkdir -p "$OUT"
SERIAL="$OUT/serial-$MODE.log"
SHOT="$OUT/screen-$MODE"
MON="$OUT/monitor-$MODE.sock"
rm -f "$SERIAL" "$SHOT.ppm" "$SHOT.png" "$MON"

ACCEL="-accel tcg -cpu max"
if [ -r /dev/kvm ] && [ -w /dev/kvm ]; then ACCEL="-accel kvm -cpu host"; fi
[ "${NO_KVM:-0}" = 1 ] && ACCEL="-accel tcg -cpu max"   # force pure emulation

KEYLOG="$OUT/keys-$MODE.log"                # COM2: one byte per key the kernel queued
rm -f "$KEYLOG"
ARGS=(-M q35 -m 512M $ACCEL -no-reboot
      -display none -serial "file:$SERIAL" -serial "file:$KEYLOG"
      -monitor "unix:$MON,server,nowait")

# shellcheck disable=SC2206
[ -n "${QEMU_EXTRA:-}" ] && ARGS+=($QEMU_EXTRA)

# Keep QEMU alive after a guest power-off unless we are testing exactly that.
[ "${EXPECT_EXIT:-0}" = 1 ] || ARGS+=(-no-shutdown)

if [ "$MODE" = uefi ]; then
    cp "$OVMF_VARS" "$OUT/ovmf_vars-test.fd"
    ARGS+=(-drive "if=pflash,format=raw,unit=0,file=$OVMF_CODE,readonly=on"
           -drive "if=pflash,format=raw,unit=1,file=$OUT/ovmf_vars-test.fd")
fi

if [ -d "$IMAGE" ]; then
    [ "$MODE" = uefi ] || { echo "directory images need uefi mode"; exit 2; }
    # vvfat is read-only; IDE/AHCI disks cannot be read-only, virtio-blk can.
    ARGS+=(-drive "if=none,id=fatdir,format=raw,file=fat:$IMAGE,readonly=on"
           -device virtio-blk-pci,drive=fatdir)
else
    # Boot from the CD even when a test disk with a valid MBR is attached.
    ARGS+=(-cdrom "$IMAGE" -boot d)
fi

"$QEMU" "${ARGS[@]}" &
QPID=$!
cleanup() { kill "$QPID" 2>/dev/null || true; wait "$QPID" 2>/dev/null || true; rm -f "$MON"; }
trap cleanup EXIT

monitor() { printf '%s\n' "$1" | socat - "UNIX-CONNECT:$MON" >>"${MON_LOG:-/dev/null}" 2>&1 || true; }

ok=0
for ((i = 0; i < TIMEOUT * 4; i++)); do
    if [ -f "$SERIAL" ] && grep -qF "$EXPECT" "$SERIAL"; then ok=1; break; fi
    if ! kill -0 "$QPID" 2>/dev/null; then break; fi
    sleep 0.25
done

keys_ok=1
# Typing: the next key goes out once the guest has queued the previous one
# (a byte on COM2, the file $KEYLOG). Fixed delays lost keys under host load: when the
# guest does not run for a moment, QEMU's PS/2 queue (16 bytes, about 8
# keys) overflows and QEMU drops the rest (docs/phase9-win32.md, 9.12).
KEY_TIMEOUT=${KEY_TIMEOUT:-$([ "$ACCEL" = "-accel tcg -cpu max" ] && echo 12 || echo 3)}
keys_in() { stat -c %s "$KEYLOG" 2>/dev/null || echo 0; }
keys_seen=""
send_key() {
    [ -n "$keys_seen" ] || keys_seen=$(keys_in)
    monitor "sendkey $1"
    keys_seen=$((keys_seen + 1))
    local w
    for ((w = 0; w < KEY_TIMEOUT * 50; w++)); do
        [ "$(keys_in)" -ge "$keys_seen" ] && { sleep 0.02; return; }
        sleep 0.02
    done
    echo "WARN: key '$1' was not received by the guest within ${KEY_TIMEOUT}s"
    keys_seen=$(keys_in)
}
# "wait"/"waitn" give up after WAIT_TIMEOUT seconds (default 20, 4x without KVM).
WAIT_TIMEOUT=${WAIT_TIMEOUT:-$([ "$ACCEL" = "-accel tcg -cpu max" ] && echo 80 || echo 20)}
WAIT_STEPS=$((WAIT_TIMEOUT * 4))
if [ "$ok" = 1 ] && { [ -n "${KEYS:-}" ] || [ -n "${MON_CMDS:-}" ]; }; then
    # Input is only useful once the shell/desktop runs (the expected string
    # may appear earlier in the boot log).
    for ((i = 0; i < TIMEOUT * 4; i++)); do
        grep -qF "Welcome to NovaOS!" "$SERIAL" && break
        sleep 0.25
    done
    sleep 0.3
    if [ -n "${MON_CMDS:-}" ]; then
        IFS=';' read -ra cmds <<< "$MON_CMDS"
        for c in "${cmds[@]}"; do
            case "$c" in
                sleep\ *) sleep "${c#sleep }" ;;
                waitn\ *)                   # "waitn N TEXT": TEXT on N lines
                    local_n=${c#waitn }; local_t=${local_n#* }; local_n=${local_n%% *}
                    for ((w = 0; w < WAIT_STEPS; w++)); do
                        [ "$(grep -cF -- "$local_t" "$SERIAL")" -ge "$local_n" ] && break
                        sleep 0.25
                    done ;;
                wait\ *)
                    for ((w = 0; w < WAIT_STEPS; w++)); do
                        grep -qF -- "${c#wait }" "$SERIAL" && break
                        sleep 0.25
                    done ;;
                sendkey\ *) send_key "${c#sendkey }" ;;
                mouse_button\ *) monitor "$c"; sleep 0.08 ;;   # fast enough for double clicks
                *) monitor "$c"; sleep 0.3 ;;
            esac
        done
    fi
fi
if [ "$ok" = 1 ] && [ -n "${KEYS:-}" ]; then
    keys_ok=0
    for k in $KEYS; do send_key "$k"; done
    for ((i = 0; i < 40; i++)); do
        if grep -qF "${KEYS_EXPECT:?KEYS_EXPECT required with KEYS}" "$SERIAL"; then keys_ok=1; break; fi
        sleep 0.25
    done
fi

exited=0
if [ "${EXPECT_EXIT:-0}" = 1 ] && [ "$keys_ok" = 1 ]; then
    for ((i = 0; i < 60; i++)); do
        if ! kill -0 "$QPID" 2>/dev/null; then exited=1; break; fi
        sleep 0.25
    done
fi

sleep "${SETTLE:-0.5}"   # let the last frame land in the framebuffer
monitor "screendump $SHOT.ppm"
sleep 0.5
monitor "quit"
wait "$QPID" 2>/dev/null || true
trap - EXIT
rm -f "$MON"

if [ -f "$SHOT.ppm" ]; then
    python3 "$HERE/ppm2png.py" "$SHOT.ppm" "$SHOT.png" && rm -f "$SHOT.ppm"
fi

echo "---- serial ($MODE) ----"
cat "$SERIAL" 2>/dev/null || true
echo "------------------------"
if [ "$ok" = 1 ] && [ "${EXPECT_EXIT:-0}" = 1 ] && [ "$exited" = 0 ]; then
    echo "FAIL [$MODE]: QEMU did not terminate after the keys were typed"
    exit 1
elif [ "$ok" = 1 ] && [ "$keys_ok" = 0 ]; then
    echo "FAIL [$MODE]: typed keys, but \"$KEYS_EXPECT\" never appeared on serial"
    exit 1
elif [ "$ok" = 1 ]; then
    echo "PASS [$MODE]: found \"$EXPECT\"${KEYS:+ and \"$KEYS_EXPECT\"} on serial; screenshot: $SHOT.png"
else
    echo "FAIL [$MODE]: \"$EXPECT\" not seen within ${TIMEOUT}s"
    exit 1
fi
