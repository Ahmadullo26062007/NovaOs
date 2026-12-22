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
# 9.8: real programs built with mingw-w64 (Lua, SQLite) on the FAT disk.
PORTS=0
[ -f build/apps/lua.exe ] && [ -f build/apps/sqlite3.exe ] && [ -f build/apps/msvcrt.dll ] && PORTS=1
if [ $PORTS = 1 ]; then
    M+=";$(type_cmd 'run lua.exe /apps/lua-test.lua alpha');wait lua: all;sleep 1"
    M+=";$(type_cmd 'run sqlite3.exe -init /apps/sqltest.sql /disk0/TEST.DB');wait sqlite: done;sleep 1.5"
    M+=";$(type_cmd 'run sqlite3.exe -init /apps/sqltest2.sql /disk0/TEST.DB');wait second run done;sleep 1.5"
    # 9.10: two writers at the same time, kept apart by LockFileEx.
    M+=";$(type_cmd 'run sqlite3.exe -init /apps/sqlconc-a.sql /disk0/CONC.DB')"
    M+=";$(type_cmd 'run sqlite3.exe -init /apps/sqlconc-b.sql /disk0/CONC.DB')"
    M+=";wait conc A: done;wait conc B: done;sleep 1.5"
    M+=";$(type_cmd 'run sqlite3.exe -init /apps/sqlconc-check.sql /disk0/CONC.DB');wait conc: integrity;sleep 1.5"
fi
# 9.10: byte-range locks (mglock.exe "hold" is a second process).
MGLOCK=0
[ -f build/apps/mglock.exe ] && [ -f build/apps/msvcrt.dll ] && MGLOCK=1
if [ $MGLOCK = 1 ]; then
    M+=";$(type_cmd 'run mglock.exe hold');wait mglock: holding"
    M+=";$(type_cmd 'run mglock.exe');wait mglock: all;sleep 0.5"
fi

# Without KVM the SQLite writers take minutes: let "wait" last longer.
[ "${NO_KVM:-0}" = 1 ] && export WAIT_TIMEOUT=${WAIT_TIMEOUT:-400}
QEMU_EXTRA="-drive id=fat,file=$IMG,format=raw,if=none -device ide-hd,drive=fat,bus=ide.4 ${FS_QEMU_EXTRA:-}" \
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
if [ $PORTS = 1 ]; then
    for want in "lua: Lua 5.4 on NovaOS" "lua: ok: io.open write + read back" "lua: ok: os.rename" \
                "lua: all 19 checks passed" "sqlite: version 3.47.2" "sqlite: rows 5000, sum 41679167500" \
                "sqlite: in transaction 10" "sqlite: after rollback 5000" "sqlite: best nova 9.50" \
                "sqlite: avg 8.2500" 'sqlite: json {"n":5000,"max":5000}' "sqlite: integrity ok" \
                "sqlite: done" "sqlite: reopened, t has 3 rows" "sqlite: big sum 41679167500" \
                "sqlite: wal rows 4" "sqlite: second run done" \
                "conc A: done, 200 rows of A" "conc B: done, 200 rows of B" \
                "conc: total 400, A 200, B 200, sum 40200" "conc: integrity ok"; do
        check "$want"
    done
    grep -q "Runtime error\|Error:" "$LOG" && { grep "Runtime error\|Error:" "$LOG" | sed 's/^/  /'; echo "  FAIL: sqlite reported an error"; fail=1; }
fi
if [ $PORTS = 1 ]; then
    # B must have started while A was still writing (so they overlapped).
    b_at=$(grep -an "Loading resources from /apps/sqlconc-b.sql" "$LOG" | head -1 | cut -d: -f1)
    a_done=$(grep -an "conc A: done" "$LOG" | head -1 | cut -d: -f1)
    if [ -n "$b_at" ] && [ -n "$a_done" ] && [ "$b_at" -lt "$a_done" ]; then
        echo "  ok: writer B started while A was still writing"
    else echo "  FAIL: the two writers did not overlap"; fail=1; fi
fi
if [ $MGLOCK = 1 ]; then
    check "mglock: holding byte 0x7fff0000: yes"
    check "mglock: ok: byte locked by another process: refused"
    check "mglock: ok: blocking lock granted when that process ended"
    check "mglock: ok: h2: ReadFile in the range refused"
    check "mglock: ok: shared range: nobody writes (owner too)"
    check "mglock: ok: blocking LockFileEx waited, then got the lock"
    check "mglock: ok: after CloseHandle(h3) the range is free"
    check "mglock: all 27 checks passed"
fi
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
if mdir -i "$P" ::/ | grep -qi "New Long Name.txt" && mdir -i "$P" "::/WINDIR/moved dir" >/dev/null 2>&1 &&
   [ "$(mtype -i "$P" "::/New Long Name.txt" | wc -c)" = 0 ]; then
    echo "  ok: renamed file and moved directory seen by the host"
else echo "  MISSING: MoveFileExA results on the host"; fail=1; fi
if [ "$(mcopy -n -i "$P" ::/TRUNC.BIN - | wc -c)" = 9000 ]; then echo "  ok: TRUNC.BIN is 9000 bytes"
else echo "  MISSING: TRUNC.BIN size"; fail=1; fi
if [ $PORTS = 1 ]; then
    mcopy -n -i "$P" ::/TEST.DB "$SCRATCH/test.db"
    if python3 -I - "$SCRATCH/test.db" <<'PY'
import sqlite3, sys
db = sqlite3.connect(sys.argv[1])
rows = db.execute("select count(*) from t").fetchone()[0]
total = db.execute("select sum(y) from big").fetchone()[0]
ok = db.execute("pragma integrity_check").fetchone()[0]
mode = db.execute("pragma journal_mode").fetchone()[0]
print(f"  host sqlite3: t={rows} rows, sum={total}, integrity={ok}, journal={mode}")
sys.exit(0 if (rows, total, ok, mode) == (4, 41679167500, "ok", "delete") else 1)
PY
    then echo "  ok: the host's SQLite reads TEST.DB written on NovaOS"
    else echo "  MISSING: TEST.DB on the host"; fail=1; fi
    mcopy -n -i "$P" ::/CONC.DB "$SCRATCH/conc.db"
    if python3 -I - "$SCRATCH/conc.db" <<'PY'
import sqlite3, sys
db = sqlite3.connect(sys.argv[1])
n, a, b, total = db.execute("select count(*), sum(who='A'), sum(who='B'), sum(n) from c").fetchone()
ok = db.execute("pragma integrity_check").fetchone()[0]
print(f"  host sqlite3: CONC.DB {n} rows (A {a}, B {b}), sum {total}, integrity={ok}")
sys.exit(0 if (n, a, b, total, ok) == (400, 200, 200, 40200, "ok") else 1)
PY
    then echo "  ok: two concurrent writers lost nothing (host check)"
    else echo "  MISSING: CONC.DB on the host"; fail=1; fi
    if mdir -i "$P" ::/ | grep -qi "TEST.*DB-\|journal\|-wal\|-shm"; then
        echo "  FAIL: SQLite left a journal/WAL file"; fail=1
    else echo "  ok: no journal or WAL file left"; fi
fi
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
