"""Analyse a Power Profiler (PPK2) recording and produce the energy evidence (RF11, RNF8, RF16).

Reads the .ppk2 file saved by nRF Connect Power Profiler (a zip with metadata.json and
session.raw: per sample a little-endian float32 current in uA and a uint16 with the digital
channels). Optionally reads the Mosquitto log (`mosquitto -v`) to mark on the trace the
instants when the broker received each reading, as an independent cross-check.

Output: <name>.png (overview, one send, 1 s and 100 ms at rest) and <name>.md (summary with
SHA-256 of the recording, averages, current levels and the events found).

Usage:
    python analisar_ppk.py RECORDING.ppk2 OUTPUT_NAME "Title" [--broker mosquitto.log] [--node 1031]
Requires numpy and matplotlib.
"""
import argparse
import datetime as dt
import hashlib
import json
import re
import zipfile

import numpy as np
import matplotlib

matplotlib.use("Agg")
import matplotlib.pyplot as plt  # noqa: E402

SAMPLE = np.dtype([("i", "<f4"), ("d", "<u2")])
# Upper edges of the current bands that describe the profile levels (mA); the rest band ends
# 3 mA above the measured floor, so the same bands fit the module (J5) and the whole board.
BANDS = [(40, "CPU ativo, rádio desligado"), (150, "rádio a receber"),
         (1000, "rádio a transmitir / calibração")]


def load(path):
    with zipfile.ZipFile(path) as z:
        meta = json.loads(z.read("metadata.json"))["metadata"]
        raw = np.frombuffer(z.read("session.raw"), dtype=SAMPLE)
    fs = int(meta["samplesPerSecond"])
    start = meta["startSystemTime"] / 1000.0  # epoch seconds (PC clock)
    return raw["i"].astype(np.float64) / 1000.0, fs, start


def sha256(path):
    h = hashlib.sha256()
    with open(path, "rb") as f:
        for chunk in iter(lambda: f.read(1 << 20), b""):
            h.update(chunk)
    return h.hexdigest()


def broker_publishes(path, node, t0, t1):
    """Epoch seconds of each telemetry PUBLISH from the node inside [t0, t1]."""
    pat = re.compile(rf"^(\d+): Received PUBLISH from econode-{node} .*'econode/{node}/telemetry'")
    out = []
    with open(path, encoding="utf-8", errors="replace") as f:
        for line in f:
            m = pat.match(line.lstrip("﻿"))
            if m and t0 <= int(m.group(1)) <= t1:
                out.append(int(m.group(1)))
    return out


def runs(mask, fs, merge_s):
    """Start/end sample indices of runs where mask is true, merging gaps shorter than merge_s."""
    idx = np.flatnonzero(mask)
    if len(idx) == 0:
        return []
    cut = np.flatnonzero(np.diff(idx) > merge_s * fs)
    starts = np.concatenate(([idx[0]], idx[cut + 1]))
    ends = np.concatenate((idx[cut], [idx[-1]])) + 1
    return list(zip(starts, ends))


def period_ms(starts_s):
    d = np.diff(starts_s) * 1000
    return (float(np.median(d)), len(starts_s)) if len(d) else (float("nan"), len(starts_s))


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("recording")
    ap.add_argument("output")
    ap.add_argument("title")
    ap.add_argument("--broker")
    ap.add_argument("--node", default="1031")
    a = ap.parse_args()

    i_ma, fs, start = load(a.recording)
    n = len(i_ma)
    dur = n / fs
    avg = i_ma.mean()
    pubs = broker_publishes(a.broker, a.node, int(start), int(start + dur)) if a.broker else []
    pubs_rel = [p - start for p in pubs]

    # Levels
    total = i_ma.sum()
    w = i_ma[: n // (fs // 100) * (fs // 100)].reshape(-1, fs // 100)
    floor = float(np.percentile(np.median(w, axis=1), 5))  # 5th percentile of 10 ms medians
    edges = [(0.0, round(floor + 3, 1), "repouso (light-sleep)")]
    for hi, name in BANDS:
        edges.append((edges[-1][1], hi, name))
    levels = []
    for lo, hi, name in edges:
        m = (i_ma >= lo) & (i_ma < hi)
        if m.any():
            levels.append((lo, hi, name, 100 * m.mean(), 100 * i_ma[m].sum() / total, i_ma[m].mean()))
    # Periodic events: short spikes above 150 mA, 2 ms windows averaging 80-100 mA (Wi-Fi beacon RX)
    spikes = [s / fs for s, _ in runs(i_ma > 150, fs, 0.005)]
    k = int(0.002 * fs)
    ma = np.convolve(i_ma, np.ones(k) / k, mode="valid")
    beacons = [s / fs for s, _ in runs((ma > 80) & (ma < 100), fs, 0.02)]
    tx = [(s, e) for s, e in runs(i_ma > 300, fs, 0.3)]
    minutes = [i_ma[m * 60 * fs:(m + 1) * 60 * fs].mean() for m in range(int(dur // 60))]

    # Plot
    fig, ax = plt.subplots(4, 1, figsize=(11, 12))
    b = i_ma[: n // (fs // 100) * (fs // 100)].reshape(-1, fs // 100)
    tb = np.arange(len(b)) / 100
    ax[0].plot(tb, b.max(axis=1), lw=0.4, color="#b0c4de", label="máximo (10 ms)")
    ax[0].plot(tb, b.mean(axis=1), lw=0.4, color="#1f6fb2", label="média (10 ms)")
    ax[0].axhline(avg, color="#c0392b", lw=1, label=f"média {avg:.2f} mA")
    for k_, p in enumerate(pubs_rel):
        ax[0].axvline(p, color="#27ae60", lw=1, ls="--", label="leitura recebida no broker" if k_ == 0 else None)
    ax[0].set_xlim(0, tb[-1])
    ax[0].set_title(f"{a.title}: {dur:.0f} s, média {avg:.2f} mA", fontsize=10)
    ax[0].legend(fontsize=8, loc="upper right")

    def zoom(axis, t0, t1, label):
        s, e = max(0, int(t0 * fs)), min(n, int(t1 * fs))
        axis.plot(np.arange(s, e) / fs, i_ma[s:e], lw=0.5, color="#1f6fb2")
        axis.set_xlim(s / fs, e / fs)
        axis.set_title(f"{label}: média {i_ma[s:e].mean():.2f} mA", fontsize=9)

    # Send window: around the first broker publish (or the first TX burst)
    ref = pubs_rel[0] if pubs_rel else (tx[0][0] / fs if tx else 1.0)
    zoom(ax[1], ref - 0.5, ref + 1.5, f"Envio de uma leitura (broker em t={ref:.2f} s)")
    # Quiet second: the 1 s window with the lowest maximum
    sec = i_ma[: int(dur) * fs].reshape(-1, fs)
    q = int(np.argmin(sec.max(axis=1)))
    zoom(ax[2], q, q + 1, f"1 s sem transmissão (t={q} s)")
    zoom(ax[3], q, q + 0.1, "100 ms sem transmissão")
    for axis in ax:
        axis.set_ylabel("mA")
        axis.grid(alpha=0.3)
    ax[-1].set_xlabel("tempo desde o início da gravação (s)")
    fig.tight_layout()
    fig.savefig(a.output + ".png", dpi=110)

    # Summary
    t_start = dt.datetime.fromtimestamp(start).strftime("%Y-%m-%d %H:%M:%S")
    lines = [
        f"# {a.title}",
        "",
        "Gerado por `tools/energia/analisar_ppk.py` a partir da gravação; não editar à mão.",
        "",
        "| | |",
        "|---|---|",
        f"| Gravação | `{a.recording.replace(chr(92), '/').split('/')[-1]}` |",
        f"| SHA-256 | `{sha256(a.recording)}` |",
        f"| Início (relógio do PC) | {t_start} |",
        f"| Duração / amostragem | {dur:.2f} s / {fs // 1000} kS/s ({n} amostras) |",
        f"| **Corrente média** | **{avg:.3f} mA** |",
        f"| Carga | {total / fs / 1000:.4f} C |",
        f"| Máximo | {i_ma.max():.1f} mA |",
        f"| Patamar de repouso | {floor:.2f} mA (percentil 5 das medianas de 10 ms) |",
        f"| Média por minuto | {', '.join(f'{m:.2f}' for m in minutes)} mA |",
        "",
        "## Patamares",
        "",
        "| Corrente (mA) | Estado provável | Tempo | Carga | Média no patamar |",
        "|---|---|---|---|---|",
    ]
    lines += [f"| {lo}–{hi} | {nm} | {tp:.1f} % | {cp:.1f} % | {mn:.2f} mA |" for lo, hi, nm, tp, cp, mn in levels]
    sp_p, sp_n = period_ms(spikes)
    be_p, be_n = period_ms(beacons)
    lines += [
        "",
        "## Eventos",
        "",
        f"- Picos acima de 150 mA: {sp_n} ({sp_n / dur:.1f}/s), intervalo mediano {sp_p:.1f} ms.",
        f"- Receções de cerca de 2 ms a 80–100 mA (beacons Wi-Fi): {be_n} ({be_n / dur:.1f}/s), "
        f"intervalo mediano {be_p:.1f} ms.",
        f"- Transmissões acima de 300 mA (agrupadas a 0,3 s): {len(tx)}, "
        f"carga total {sum(i_ma[s:e].sum() for s, e in tx) / fs:.1f} mC "
        f"({100 * sum(i_ma[s:e].sum() for s, e in tx) / total:.1f} % do total).",
    ]
    if a.broker:
        lines += [
            f"- Leituras recebidas no broker durante a gravação: {len(pubs)}, em t = "
            + ", ".join(f"{p:.1f}" for p in pubs_rel) + " s.",
            "  Intervalos: " + ", ".join(str(d) for d in np.diff(pubs)) + " s. O broker regista o segundo "
            "inteiro e o início da gravação vem do relógio do PC, por isso o alinhamento com o traço "
            "é aproximado (cerca de 1 s).",
        ]
    with open(a.output + ".md", "w", encoding="utf-8") as f:
        f.write("\n".join(lines) + "\n")
    print("\n".join(lines))


if __name__ == "__main__":
    main()
