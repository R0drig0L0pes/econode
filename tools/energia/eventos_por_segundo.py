"""Per-second view of a PPK2 recording: average current, radio spikes and Wi-Fi beacons.

Used to show the effect of a state change during a recording (for example, a BLE connection
opened and closed by hand). Output: <name>.png and <name>.csv.

Usage:
    python eventos_por_segundo.py RECORDING.ppk2 OUTPUT_NAME "Title" [--mark T:label ...]
Requires numpy and matplotlib.
"""
import argparse

import numpy as np
import matplotlib

matplotlib.use("Agg")
import matplotlib.pyplot as plt  # noqa: E402

from analisar_ppk import load, runs  # same reader and run detection as the main analysis


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("recording")
    ap.add_argument("output")
    ap.add_argument("title")
    ap.add_argument("--mark", action="append", default=[], help="T:label, seconds from the start")
    a = ap.parse_args()

    i_ma, fs, _ = load(a.recording)
    secs = int(len(i_ma) / fs)
    spikes = np.array([s / fs for s, _ in runs(i_ma > 150, fs, 0.005)])
    k = int(0.002 * fs)
    ma = np.convolve(i_ma, np.ones(k) / k, mode="valid")
    beacons = np.array([s / fs for s, _ in runs((ma > 80) & (ma < 100), fs, 0.02)])
    rows = []
    for s in range(secs):
        rows.append((s, i_ma[s * fs:(s + 1) * fs].mean(),
                     int(((spikes >= s) & (spikes < s + 1)).sum()),
                     int(((beacons >= s) & (beacons < s + 1)).sum())))
    r = np.array(rows)
    np.savetxt(a.output + ".csv", r, delimiter=";", fmt=["%d", "%.3f", "%d", "%d"],
               header="segundo;corrente_media_mA;picos_acima_150mA;beacons_wifi", comments="")

    fig, ax = plt.subplots(2, 1, figsize=(11, 6), sharex=True)
    ax[0].step(r[:, 0], r[:, 1], where="post", color="#1f6fb2")
    ax[0].set_ylabel("média por segundo (mA)")
    ax[0].set_title(f"{a.title}: média {i_ma.mean():.2f} mA", fontsize=10)
    ax[1].step(r[:, 0], r[:, 2], where="post", color="#c0392b", label="picos > 150 mA por segundo")
    ax[1].step(r[:, 0], r[:, 3], where="post", color="#27ae60", label="beacons Wi-Fi por segundo")
    ax[1].set_ylabel("eventos / s")
    ax[1].set_xlabel("tempo desde o início da gravação (s)")
    ax[1].legend(fontsize=8, loc="upper right")
    for m in a.mark:
        t, label = m.split(":", 1)
        for axis in ax:
            axis.axvline(float(t), color="black", lw=1, ls="--")
        ax[0].text(float(t), ax[0].get_ylim()[1] * 0.95, " " + label, fontsize=8, va="top")
    for axis in ax:
        axis.grid(alpha=0.3)
    fig.tight_layout()
    fig.savefig(a.output + ".png", dpi=110)
    print("saved", a.output + ".png", a.output + ".csv")


if __name__ == "__main__":
    main()
