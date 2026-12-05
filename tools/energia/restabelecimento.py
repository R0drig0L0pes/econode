"""Re-establishment time per transport (RF16), from the log of the server on the PC.

The server is stopped for ~30 s and started again; for each start found in the log this prints the
time until the first reading from the node, and the seq of the readings when the log has them (to
check that none was lost: the firmware keeps them in the queue on the card and delivers them in order).

Recognised logs:
  mosquitto -v (mqtt://, ws://):  "<unix>: mosquitto version ... starting", "<unix>: Received PUBLISH ... 'econode/1031/telemetry'"
  servidor_coap_medicao.py:       "<unix> <hh:mm:ss> coap server on ...", "... POST from ... seq=N"
  tools/coaps/servidor_coaps.py:  "<hh:mm:ss> coaps server on ...", "<hh:mm:ss> <ip> POST {json} -> 2.04"

    python tools/energia/restabelecimento.py <server log> [...]
"""
import json
import re
import sys

START = re.compile(r"mosquitto version .* starting|coaps? server on")
READING = re.compile(r"Received PUBLISH .*'econode/1031/telemetry'|POST from|\sPOST\s")


def when(line):
    m = re.match(r"(\d{9,}(?:\.\d+)?)[: ]", line)
    if m:
        return float(m.group(1))
    m = re.match(r"(\d\d):(\d\d):(\d\d)", line)
    if m:
        h, mi, s = map(int, m.groups())
        return h * 3600 + mi * 60 + s
    return None


def seq_of(line):
    m = re.search(r"seq=(\d+)", line)
    if m:
        return int(m.group(1))
    m = re.search(r"POST (\{.*\}) ->", line)
    if m:
        try:
            return json.loads(m.group(1)).get("seq")
        except ValueError:
            return None
    return None


def main():
    for path in sys.argv[1:]:
        print(f"== {path}")
        start, seqs = None, []
        for line in open(path, encoding="utf-8", errors="replace"):
            t = when(line)
            if t is None:
                continue
            if START.search(line):
                start = t
                continue
            if READING.search(line):
                s = seq_of(line)
                if s is not None:
                    seqs.append(s)
                if start is not None:
                    print(f"server start -> first reading: {t - start:.1f} s"
                          + (f" (seq {s})" if s is not None else ""))
                    start = None
        if seqs:
            gaps = [(a, b) for a, b in zip(seqs, seqs[1:]) if b != a + 1]
            print(f"readings with seq: {len(seqs)}, from {seqs[0]} to {seqs[-1]}, "
                  f"gaps/out of order: {gaps if gaps else 'none'}")


if __name__ == "__main__":
    main()
