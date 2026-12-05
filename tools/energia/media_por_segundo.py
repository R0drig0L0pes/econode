"""Mean current per second (or per window) of a PPK2 recording, using only the standard library.

Reads the .ppk2 file saved by nRF Connect Power Profiler (a zip with metadata.json and session.raw:
per sample a little-endian float32 current in uA and a uint16 with the digital channels), prints its
SHA-256, the overall mean, and the mean of every window.

    python tools/energia/media_por_segundo.py <file>.ppk2              # 1 s windows
    python tools/energia/media_por_segundo.py <file>.ppk2 0.01 20.5 22.3  # 10 ms windows, 20.5-22.3 s
"""
import hashlib
import json
import struct
import sys
import zipfile


def main():
    path = sys.argv[1]
    window_s = float(sys.argv[2]) if len(sys.argv) > 2 else 1.0
    print("sha256", hashlib.sha256(open(path, "rb").read()).hexdigest())
    with zipfile.ZipFile(path) as z:
        fs = int(json.loads(z.read("metadata.json"))["metadata"]["samplesPerSecond"])
        raw = z.read("session.raw")
    n = len(raw) // 6
    t0 = int(float(sys.argv[3]) * fs) if len(sys.argv) > 3 else 0
    t1 = min(n, int(float(sys.argv[4]) * fs)) if len(sys.argv) > 4 else n
    w = max(1, int(window_s * fs))
    total = sum(x[0] for x in struct.iter_unpack("<fH", raw[: n * 6]))
    print(f"fs {fs} samples {n} duration {n / fs:.1f} s mean {total / n / 1000:.3f} mA")
    out = []
    for s in range(t0, t1, w):
        v = [x[0] for x in struct.iter_unpack("<fH", raw[s * 6:min(t1, s + w) * 6])]
        out.append(f"{s / fs:g}:{sum(v) / len(v) / 1000:.1f}")
    print(" ".join(out))


if __name__ == "__main__":
    main()
