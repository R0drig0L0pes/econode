"""Charge of each radio window in a PPK2 recording, using only the standard library.

Averages the trace in 10 ms bins, takes as windows the runs of bins above 6 mA (gaps under 0.5 s are
merged), and prints for each window its duration, mean, maximum 10 ms bin and charge, in total and
above the deep-sleep floor (median of the bins under 6 mA). Also prints the SHA-256 of the file, the
recording start (PC clock, Unix time) and the overall mean.

    python tools/energia/janelas_ppk.py <file>.ppk2
"""
import hashlib
import json
import struct
import sys
import zipfile

THRESHOLD_MA = 6.0
BIN_S = 0.01
MERGE_BINS = 50


def main():
    path = sys.argv[1]
    print("sha256", hashlib.sha256(open(path, "rb").read()).hexdigest())
    with zipfile.ZipFile(path) as z:
        meta = json.loads(z.read("metadata.json"))["metadata"]
        raw = z.read("session.raw")
    fs = int(meta["samplesPerSecond"])
    n = len(raw) // 6
    w = int(fs * BIN_S)
    bins = []
    for s in range(0, n - w + 1, w):
        bins.append(sum(x[0] for x in struct.iter_unpack("<fH", raw[s * 6:(s + w) * 6])) / w / 1000)
    print(f"start {meta['startSystemTime'] / 1000:.1f} duration {len(bins) * BIN_S:.1f} s "
          f"mean {sum(bins) / len(bins):.3f} mA")

    runs, cur = [], None
    for i, v in enumerate(bins):
        if v > THRESHOLD_MA:
            if cur and i - cur[1] <= MERGE_BINS:
                cur[1] = i
            else:
                cur = [i, i]
                runs.append(cur)
    low = sorted(v for v in bins if v < THRESHOLD_MA)
    floor = low[len(low) // 2]
    print(f"deep-sleep floor (median) {floor:.2f} mA")
    for a, b in runs:
        seg = bins[a:b + 1]
        q = sum(seg) * BIN_S
        qx = sum(v - floor for v in seg) * BIN_S
        print(f"window t={a * BIN_S:.2f}-{(b + 1) * BIN_S:.2f} s dur {(b + 1 - a) * BIN_S:.2f} s "
              f"mean {sum(seg) / len(seg):.1f} mA max10ms {max(seg):.0f} mA "
              f"charge {q:.1f} mC (above floor {qx:.1f} mC)")


if __name__ == "__main__":
    main()
