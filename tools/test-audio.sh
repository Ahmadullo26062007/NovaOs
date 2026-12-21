#!/usr/bin/env bash
# NovaOS — audio test: AC'97 output is recorded by QEMU into a WAV file and
# analysed on the host ("beep" = 440 Hz square, "tone" = 440/660/880 Hz).
set -euo pipefail
ISO=${1:?iso}
OUT=${2:-build/test-audio}
mkdir -p "$OUT"
rm -f "$OUT/out.wav"
M="sendkey b;sendkey e;sendkey e;sendkey p;sendkey ret;sleep 1.0"
M+=";sendkey r;sendkey u;sendkey n;sendkey spc;sendkey t;sendkey o;sendkey n;sendkey e;sendkey ret;wait tone: done"
QEMU_EXTRA="-audiodev wav,id=snd0,path=$OUT/out.wav -device AC97,audiodev=snd0" \
MON_CMDS="$M" SETTLE=0.5 tools/qemu-test.sh uefi "$ISO" "$OUT" "AC'97 at" 2>&1 | grep -v "Could not create a backend"
python3 tools/analyze-wav.py "$OUT/out.wav" 440 440 660 880
