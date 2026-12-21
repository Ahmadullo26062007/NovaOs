#!/usr/bin/env bash
# NovaOS — builds a 64 MiB disk image with an MBR and one FAT32 partition
# (starting at 1 MiB) and fills it with test files. No root needed: only
# regular files are touched.
#   tools/mk-fat-image.sh <image> [file-to-copy ...]
set -euo pipefail
IMG=${1:?image}
shift
rm -f "$IMG"
truncate -s 64M "$IMG"
# LABEL=gpt for a GPT disk (Microsoft basic data partition), default MBR.
if [ "${LABEL:-dos}" = gpt ]; then
    printf 'label: gpt\nstart=2048, size=126976, type=EBD0A0A2-B9E5-4433-87C0-68B6B72699C7\n' | sfdisk -q "$IMG"
else
    printf 'label: dos\nstart=2048, type=c\n' | sfdisk -q "$IMG"
fi
# MBR: 63 MiB partition (64512 KiB); GPT: 62 MiB (the backup GPT lives at
# the end of the disk). 512-byte clusters: many clusters to exercise.
KIB=$([ "${LABEL:-dos}" = gpt ] && echo 63488 || echo 64512)
mkfs.fat -F 32 -s 1 -n NOVATEST --offset 2048 "$IMG" "$KIB" >/dev/null
export MTOOLS_SKIP_CHECK=1
P="$IMG@@1M"
TMP=$(mktemp -d)
trap 'rm -rf "$TMP"' EXIT
printf 'Hello from a FAT32 disk created on the host.\n' > "$TMP/README.TXT"
printf 'This file has a long, mixed-case name with spaces.\n' > "$TMP/Long File Name Test.txt"
printf 'notes in a subdirectory\n' > "$TMP/notes.txt"
mcopy -i "$P" "$TMP/README.TXT" "$TMP/Long File Name Test.txt" ::/
mmd -i "$P" ::/DOCS
mcopy -i "$P" "$TMP/notes.txt" ::/DOCS/
for f in "$@"; do mcopy -i "$P" "$f" ::/; done
mdir -i "$P" -/ ::/ | grep -vE '^$|Volume|Directory for|files|bytes free' || true
