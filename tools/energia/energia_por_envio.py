"""Energy of each reading sent, for firmware that stays connected (RF16), standard library only.

For every reading in the server log that falls inside the PPK2 recording, integrates the current above
the local baseline in a window around the moment the server received it. The baseline is the median of
the 10 ms bins in the 10 s before the window. The same is done for control windows halfway between
readings, where nothing is sent, so the difference between the two is the cost of a reading.

    python tools/energia/energia_por_envio.py <file>.ppk2 <server log> [half_window_s] [skip_s]

skip_s (default 60) leaves out the start of the recording: moving the board from USB to the PPK2
restarts it, and right after boot it reconnects and sends the readings queued on the card in a burst.
Readings received less than 1 s apart count as one event.

Server log lines are matched as in restabelecimento.py (mosquitto -v, servidor_coap_medicao.py,
tools/coaps/servidor_coaps.py); times are taken from the Unix time at the start of the line, or from
hh:mm:ss on the recording's day.
"""
import json
import re
import statistics
import struct
import sys
import time
import zipfile

READING = re.compile(r"Received PUBLISH .*'econode/1031/telemetry'|POST from|\sPOST\s")


def server_times(path, day_start):
    out = []
    for line in open(path, encoding="utf-8", errors="replace"):
        if not READING.search(line):
            continue
        m = re.match(r"(\d{9,}(?:\.\d+)?)[: ]", line)
        if m:
            out.append(float(m.group(1)))
            continue
        m = re.match(r"(\d\d):(\d\d):(\d\d)", line)
        if m:
            h, mi, s = map(int, m.groups())
            out.append(day_start + h * 3600 + mi * 60 + s)
    return out


def main():
    ppk, log = sys.argv[1], sys.argv[2]
    half = float(sys.argv[3]) if len(sys.argv) > 3 else 1.5
    skip = float(sys.argv[4]) if len(sys.argv) > 4 else 60.0
    with zipfile.ZipFile(ppk) as z:
        meta = json.loads(z.read("metadata.json"))["metadata"]
        raw = z.read("session.raw")
    fs = int(meta["samplesPerSecond"])
    start = meta["startSystemTime"] / 1000.0
    w = fs // 100
    n = len(raw) // 6
    bins = [sum(x[0] for x in struct.iter_unpack("<fH", raw[s * 6:(s + w) * 6])) / w / 1000
            for s in range(0, n - w + 1, w)]
    dur = len(bins) / 100
    lt = time.localtime(start)
    day_start = time.mktime((lt.tm_year, lt.tm_mon, lt.tm_mday, 0, 0, 0, 0, 0, -1))
    events = []
    for t in sorted(server_times(log, day_start)):
        t -= start
        if max(skip, 10) + half < t < dur - half and (not events or t - events[-1] >= 1.0):
            events.append(t)

    def excess(t):
        a, b = int((t - half) * 100), int((t + half) * 100)
        base = statistics.median(bins[a - 1000:a])
        return sum(v - base for v in bins[a:b]) * 0.01, base  # mC, mA

    rest = bins[int(skip * 100):]
    print(f"{ppk}: mean {sum(bins) / len(bins):.2f} mA over {dur:.0f} s; "
          f"after the first {skip:.0f} s: {sum(rest) / len(rest):.2f} mA; window +/-{half} s")
    ev = []
    for t in events:
        q, base = excess(t)
        ev.append(q)
        print(f"reading at t={t:6.1f} s: {q:6.1f} mC above baseline {base:.1f} mA")
    ctl = []
    for a, b in zip(events, events[1:]):
        q, base = excess((a + b) / 2)
        ctl.append(q)
        print(f"control at t={(a + b) / 2:6.1f} s: {q:6.1f} mC above baseline {base:.1f} mA")
    if ev:
        print(f"readings: n={len(ev)}, median {statistics.median(ev):.1f} mC, mean {statistics.mean(ev):.1f} mC")
    if ctl:
        print(f"control (no reading): n={len(ctl)}, median {statistics.median(ctl):.1f} mC, mean {statistics.mean(ctl):.1f} mC")


if __name__ == "__main__":
    main()
