#!/usr/bin/env bash
# NovaOS — file system test (Phase 8.1).
#  1. host builds an MBR + FAT32 image (mkfs.fat, mtools) with test files,
#  2. NovaOS reads it (LFN, subdirectories), runs an ELF and a PE from it,
#     writes/appends/creates/deletes through the shell and runs fstest,
#  3. host checks the result with mtools and fsck.fat.
set -euo pipefail
ISO=${1:?iso}
OUT=${2:-build/test-fs}
mkdir -p "$OUT"
IMG="$OUT/fat.img"
SCRATCH=$(mktemp -d)
trap 'rm -rf "$SCRATCH"' EXIT
tools/mk-fat-image.sh "$IMG" build/apps/hello.elf build/apps/winhello.exe >/dev/null

type_cmd() { local out="" c; for ((i = 0; i < ${#1}; i++)); do c=${1:i:1}
    case "$c" in " ") c=spc ;; ".") c=dot ;; "/") c=slash ;; "-") c=minus ;;
    [A-Z]) c="shift-$(echo "$c" | tr A-Z a-z)" ;; esac; out+="sendkey $c;"; done
    echo "${out}sendkey ret"; }

M="$(type_cmd 'ls /disk0');sleep 0.3"
M+=";$(type_cmd 'cat /disk0/Long File Name Test.txt');sleep 0.3"
M+=";$(type_cmd 'cat /disk0/DOCS/notes.txt');sleep 0.3"
M+=";$(type_cmd 'mkdir /disk0/novaos');sleep 0.3"
M+=";$(type_cmd 'write /disk0/novaos/LongNameFromNova.txt Written by NovaOS');sleep 0.3"
M+=";$(type_cmd 'append /disk0/novaos/LongNameFromNova.txt second line');sleep 0.3"
M+=";$(type_cmd 'write /disk0/TMP.TXT x');sleep 0.3;$(type_cmd 'rm /disk0/TMP.TXT');sleep 0.3"
M+=";$(type_cmd 'write /apps/x y');sleep 0.3"
M+=";$(type_cmd 'run /disk0/hello.elf');wait Hello from userspace"
M+=";$(type_cmd 'run /disk0/winhello.exe');wait ExitProcess"
M+=";$(type_cmd 'run fstest');wait 'fstest' exited"
M+=";$(type_cmd 'run winfile.exe');wait winfile: done"
[ -f build/apps/msvcrt.dll ] && M+=";$(type_cmd 'run wincrtio.exe');wait wincrtio: done"

QEMU_EXTRA="-drive id=fat,file=$IMG,format=raw,if=none -device ide-hd,drive=fat,bus=ide.4" \
MON_CMDS="$M" SETTLE=0.5 tools/qemu-test.sh uefi "$ISO" "$OUT" "mounted fat32 on /disk0"

LOG="$OUT/serial-uefi.log"
fail=0
check() { if grep -qF -- "$1" "$LOG"; then echo "  ok: $1"; else echo "  MISSING: $1"; fail=1; fi; }
check "sata0: 1 partition(s)"
check "Long File Name Test.txt      51"
check "This file has a long, mixed-case name with spaces."
check "notes in a subdirectory"
check "wrote 18 bytes to /disk0/novaos/LongNameFromNova.txt"
check "write: /apps/x: read-only file system"
check "Hello from userspace!"
check "Hello from a Windows PE executable!"
check "fstest: all checks passed"
check "winfile: all checks passed"
[ -f build/apps/msvcrt.dll ] && check "wincrtio: all checks passed"
grep -q "FAILED" "$LOG" && { grep "FAILED" "$LOG" | sed 's/^/  /'; echo "  FAIL: a check failed"; fail=1; }

# Host side: the image NovaOS wrote must be readable and consistent.
export MTOOLS_SKIP_CHECK=1
P="$IMG@@1M"
if [ "$(mtype -i "$P" ::/novaos/LongNameFromNova.txt)" = $'Written by NovaOS\nsecond line' ]; then
    echo "  ok: host reads the file NovaOS wrote (long name)"
else echo "  MISSING: host view of LongNameFromNova.txt"; fail=1; fi
mcopy -n -i "$P" "::/fstest/Data File.bin" "$SCRATCH/data.bin"
if python3 -c "import sys; d=open(sys.argv[1],'rb').read(); sys.exit(d != bytes((i*7+3)&255 for i in range(5000)))" "$SCRATCH/data.bin"; then
    echo "  ok: 5000-byte file identical on the host"
else echo "  MISSING: Data File.bin content"; fail=1; fi
# Files written through the Win32 API and through msvcrt (text mode: \r\n).
if [ "$(mtype -i "$P" ::/WINFILE.TXT)" = $'Written by a Windows program on NovaOS\r\nline two\r' ]; then
    echo "  ok: host reads WINFILE.TXT written with WriteFile"
else echo "  MISSING: host view of WINFILE.TXT"; fail=1; fi
if mdir -i "$P" ::/WINDIR | grep -qi "inner    txt"; then echo "  ok: CreateDirectoryA + file inside"
else echo "  MISSING: WINDIR/inner.txt"; fail=1; fi
if mdir -i "$P" ::/ | grep -qi "SCRATCH  TMP"; then echo "  FAIL: DeleteFileA left SCRATCH.TMP"; fail=1
else echo "  ok: DeleteFileA removed SCRATCH.TMP"; fi
if [ -f build/apps/msvcrt.dll ]; then
    if [ "$(mtype -i "$P" ::/CRTIO.TXT | od -An -c | tr -s ' ')" = "$(printf 'pi=3.142 n=42\r\nsecond line\r\n' | od -An -c | tr -s ' ')" ]; then
        echo "  ok: host reads CRTIO.TXT (msvcrt fprintf, text mode \\r\\n)"
    else echo "  MISSING: host view of CRTIO.TXT"; fail=1; fi
fi
if mdir -i "$P" ::/ | grep -q "TMP      TXT"; then echo "  FAIL: deleted file still present"; fail=1; else echo "  ok: deleted file gone"; fi
dd if="$IMG" of="$SCRATCH/part.img" bs=512 skip=2048 status=none
if fsck.fat -n "$SCRATCH/part.img" >"$SCRATCH/fsck.txt" 2>&1; then
    echo "  ok: fsck.fat finds no errors"
else cat "$SCRATCH/fsck.txt"; echo "  FAIL: fsck.fat"; fail=1; fi
# GPT disk with a non-QEMU model: must be found and mounted read-only, and
# its content must stay byte-for-byte unchanged.
LABEL=gpt tools/mk-fat-image.sh "$OUT/gpt.img" >/dev/null
cp "$OUT/gpt.img" "$SCRATCH/gpt-orig.img"
M2="$(type_cmd 'ls /disk0');sleep 0.3;$(type_cmd 'write /disk0/x.txt y');sleep 0.3;$(type_cmd 'mkdir /disk0/d');sleep 0.5"
QEMU_EXTRA="-drive id=g,file=$OUT/gpt.img,format=raw,if=none -device ide-hd,drive=g,bus=ide.4,model=ACME-REAL-DISK" \
MON_CMDS="$M2" SETTLE=0.5 tools/qemu-test.sh bios "$ISO" "$OUT/gpt" "mounted fat32 on /disk0 (read-only)"
LOG2="$OUT/gpt/serial-bios.log"
for want in "sata0: 1 partition(s)" "README.TXT" "write: /disk0/x.txt: read-only file system" \
            "mkdir: /disk0/d: read-only file system"; do
    if grep -qF -- "$want" "$LOG2"; then echo "  ok (gpt): $want"; else echo "  MISSING (gpt): $want"; fail=1; fi
done
if cmp -s "$OUT/gpt.img" "$SCRATCH/gpt-orig.img"; then echo "  ok (gpt): image unchanged"
else echo "  FAIL (gpt): read-only disk was modified"; fail=1; fi

[ $fail = 0 ] && echo "PASS: file systems" || { echo "FAIL: file systems"; exit 1; }
