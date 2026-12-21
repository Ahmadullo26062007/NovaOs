#!/usr/bin/env python3
"""NovaOS test disk image: create it, and verify what the kernel wrote.

    tools/test-disk.py create <image>   16 MiB raw image with known content
    tools/test-disk.py verify <image>   check the kernel's write test result
    tools/test-disk.py untouched <image> check that nothing was written at all

Layout (512-byte sectors):
  sector 0      "NOVAOS-TESTDISK\\0" followed by the read pattern
  sector k > 0  read pattern:  byte i = (k + i) & 0xFF, first 8 bytes = k (LE)
  sectors 1000..1002 are overwritten by the kernel with the write pattern:
                byte i of sector k = ((k * 7 + i) ^ 0xA5) & 0xFF
Must stay in sync with selftest_disk() in kernel/core/selftest.c.
"""
import struct
import sys

SECTOR = 512
SECTORS = 16 * 1024 * 1024 // SECTOR
SIGNATURE = b"NOVAOS-TESTDISK\0"
WRITE_LBA, WRITE_COUNT = 1000, 3


def read_pattern(k):
    data = bytearray((k + i) & 0xFF for i in range(SECTOR))
    data[0:8] = struct.pack("<Q", k)
    return bytes(data)


def write_pattern(k):
    return bytes(((k * 7 + i) ^ 0xA5) & 0xFF for i in range(SECTOR))


def create(path):
    with open(path, "wb") as f:
        for k in range(SECTORS):
            s = read_pattern(k)
            if k == 0:
                s = SIGNATURE + s[len(SIGNATURE):]
            f.write(s)


def untouched(path):
    with open(path, "rb") as f:
        img = f.read()
    for k in range(1, SECTORS):
        if img[k * SECTOR:(k + 1) * SECTOR] != read_pattern(k):
            print(f"FAIL: sector {k} was modified, but the disk should be read-only")
            return 1
    print("PASS: image unchanged (writes to a non-QEMU disk were refused)")
    return 0


def verify(path):
    with open(path, "rb") as f:
        img = f.read()
    ok = True
    for k in range(WRITE_LBA, WRITE_LBA + WRITE_COUNT):
        if img[k * SECTOR:(k + 1) * SECTOR] != write_pattern(k):
            print(f"FAIL: sector {k} does not hold the kernel's write pattern")
            ok = False
    for k in list(range(1, WRITE_LBA)) + [WRITE_LBA + WRITE_COUNT]:
        if img[k * SECTOR:(k + 1) * SECTOR] != read_pattern(k):
            print(f"FAIL: sector {k} was modified unexpectedly")
            ok = False
            break
    if ok:
        print(f"PASS: sectors {WRITE_LBA}-{WRITE_LBA + WRITE_COUNT - 1} written "
              "by NovaOS reached the image; neighbours untouched")
    return 0 if ok else 1


if __name__ == "__main__":
    if len(sys.argv) != 3 or sys.argv[1] not in ("create", "verify", "untouched"):
        print(__doc__)
        sys.exit(2)
    if sys.argv[1] == "create":
        create(sys.argv[2])
    elif sys.argv[1] == "untouched":
        sys.exit(untouched(sys.argv[2]))
    else:
        sys.exit(verify(sys.argv[2]))
