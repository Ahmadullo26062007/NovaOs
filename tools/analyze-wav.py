#!/usr/bin/env python3
"""Find tones in a WAV file recorded by QEMU's "wav" audio backend.

    tools/analyze-wav.py <file.wav> <expected Hz> [<expected Hz> ...]

Splits the audible part into 50 ms windows, estimates each window's
frequency from zero crossings and checks that the expected frequencies
appear in that order (each within 5 %). Exit code 0 = all found.
"""
import struct
import sys
import wave


def main():
    path, expected = sys.argv[1], [float(x) for x in sys.argv[2:]]
    with wave.open(path, "rb") as w:
        rate, ch, width = w.getframerate(), w.getnchannels(), w.getsampwidth()
        raw = w.readframes(w.getnframes())
    if width != 2:
        print(f"unsupported sample width {width}")
        return 2
    samples = struct.unpack(f"<{len(raw) // 2}h", raw)[::ch]     # left channel
    print(f"{path}: {len(samples) / rate:.2f} s at {rate} Hz, {ch} channel(s)")

    win = rate // 20
    freqs = []
    for start in range(0, len(samples) - win, win):
        block = samples[start:start + win]
        peak = max(abs(v) for v in block)
        if peak < 1000:
            continue                                   # silence
        crossings = sum(1 for a, b in zip(block, block[1:]) if (a < 0) != (b < 0))
        freqs.append(crossings * rate / (2 * win))
    audible = len(freqs) * 0.05
    print(f"audible: {audible:.2f} s; window frequencies (Hz): "
          + " ".join(f"{f:.0f}" for f in freqs[:40]))

    # A stuck DC level (loud but no crossings for >= 150 ms) is a click/pop.
    run = longest = 0
    for f in freqs:
        run = run + 1 if f < 30 else 0
        longest = max(longest, run)
    if longest >= 3:
        print(f"FAIL: {longest * 50} ms of DC offset (stuck sample after playback)")
        return 1

    pos, ok = 0, True
    for target in expected:
        while pos < len(freqs) and abs(freqs[pos] - target) > target * 0.05:
            pos += 1
        if pos == len(freqs):
            print(f"FAIL: no {target:.0f} Hz tone (in order)")
            ok = False
            break
        print(f"found {target:.0f} Hz (measured {freqs[pos]:.0f} Hz)")
        while pos < len(freqs) and abs(freqs[pos] - target) <= target * 0.05:
            pos += 1
    print("PASS: audio" if ok else "FAIL: audio")
    return 0 if ok else 1


if __name__ == "__main__":
    sys.exit(main())
