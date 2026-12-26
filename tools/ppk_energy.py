#!/usr/bin/env python3
"""Energy and spectrum analysis of one nRF Power Profiler (PPK2) CSV export.

Expects the app's export: Timestamp(ms),Current(uA),D0-D7. The GPIO trigger
(P0_29 / Arduino D2) goes to a PPK2 logic input; the firmware holds it high for
the whole burst of N operations. If no trigger edge is present the burst is
found from the current level instead (and the report says so).

Reports
  * burst duration, mean current, total energy, energy per operation
  * net energy per operation = burst energy minus the pre-burst busy-wait
    power over the same duration (the firmware's settle loop keeps the core
    active doing nothing, so this isolates what the crypto itself adds)
  * Welch power spectrum of the burst current: the strongest low-frequency
    peak is the per-operation repetition rate, a cross-check on DWT timing
  * a PNG with trace, burst window, spectrum and spectrogram

Usage
  python ppk_energy.py <export.csv> --ops 500 --label wolfssl_mlkem768 \
      [--voltage 3.3] [--channel 0] [--out results/energy]
"""
import argparse
import json
import os
import sys

import numpy as np
import pandas as pd
from scipy import signal


def load(path):
    d = pd.read_csv(path, low_memory=False)
    t_ms = d.iloc[:, 0].to_numpy(dtype=float)
    i_ua = d.iloc[:, 1].to_numpy(dtype=float)
    dig = d.iloc[:, 2].astype(str).to_numpy() if d.shape[1] > 2 else None
    return t_ms, i_ua, dig


def trigger_windows(dig, ch):
    """High runs of logic channel `ch`. Undefined samples ('X', '-') count low."""
    if dig is None:
        return []
    hi = np.array([len(s) > ch and s[ch] == "1" for s in dig])
    if hi.mean() > 0.98 or hi.mean() < 0.0001:
        return []          # floating or unconnected input: no usable trigger
    edges = np.diff(hi.astype(np.int8))
    starts = list(np.where(edges == 1)[0] + 1)
    ends = list(np.where(edges == -1)[0] + 1)
    if hi[0]:
        starts.insert(0, 0)
    if hi[-1]:
        ends.append(len(hi))
    return [(a, b) for a, b in zip(starts, ends) if b - a > 10]


def otsu(x, bins=256):
    """Threshold that best splits x into two groups (Otsu)."""
    h, e = np.histogram(x, bins=bins)
    c = (e[:-1] + e[1:]) / 2
    w = np.cumsum(h)
    m = np.cumsum(h * c)
    wt, mt = w[-1], m[-1]
    w1 = wt - w
    ok = (w > 0) & (w1 > 0)
    between = np.zeros_like(c, dtype=float)
    between[ok] = (mt * w[ok] / wt - m[ok]) ** 2 / (w[ok] * w1[ok])
    return c[np.argmax(between)]


def level_windows(i_ua, fs):
    """Fallback without a trigger: find the crypto bursts from the current.

    The firmware cycles through three levels: a 12 MHz gap (lowest), a 150 MHz
    busy-wait (middle) and the burst (highest). Smooth over 20 ms, split the
    gap from the 150 MHz part, then split the 150 MHz part into busy-wait and
    burst. Each split uses Otsu's threshold, so no level is hard-coded."""
    k = max(1, int(0.02 * fs))
    sm = np.convolve(i_ua, np.ones(k) / k, mode="same")
    t_active = otsu(sm)
    active = sm[sm > t_active]
    t_burst = otsu(active) if len(active) > 1000 else t_active
    above = sm > t_burst
    # close short dips inside a burst (under 100 ms)
    gap = int(0.1 * fs)
    idx = np.flatnonzero(above)
    if len(idx):
        breaks = np.flatnonzero(np.diff(idx) > 1)
        for bi in breaks:
            a0, a1 = idx[bi], idx[bi + 1]
            if a1 - a0 < gap:
                above[a0:a1] = True
    edges = np.diff(above.astype(np.int8))
    starts = list(np.where(edges == 1)[0] + 1)
    ends = list(np.where(edges == -1)[0] + 1)
    if above[0]:
        starts.insert(0, 0)
    if above[-1]:
        ends.append(len(above))
    min_len = int(0.05 * fs)          # ignore anything under 50 ms
    return [(a, b) for a, b in zip(starts, ends) if b - a > min_len]


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("csv")
    ap.add_argument("--ops", type=int, required=True, help="operations per burst")
    ap.add_argument("--label", required=True)
    ap.add_argument("--voltage", type=float, default=3.3)
    ap.add_argument("--channel", type=int, default=0, help="logic channel of the trigger")
    ap.add_argument("--out", default="results/energy")
    a = ap.parse_args()

    t_ms, i_ua, dig = load(a.csv)
    dt = float(np.median(np.diff(t_ms))) / 1000.0     # s
    fs = 1.0 / dt

    wins = trigger_windows(dig, a.channel)
    source = "gpio-D%d" % a.channel
    if not wins:
        wins = level_windows(i_ua, fs)
        source = "current-level (no trigger edge found)"
    if not wins:
        print("no burst found")
        return 1
    # Keep complete bursts: drop glitches and a burst cut off by the start or
    # end of the recording (shorter than 80% of the longest).
    longest = max(e - s for s, e in wins)
    full = [(s, e) for s, e in wins
            if e - s >= 0.8 * longest and s > 0 and e < len(i_ua)]
    if not full:
        full = [max(wins, key=lambda w: w[1] - w[0])]

    v = a.voltage
    per = []
    for s0, s1 in full:
        seg = i_ua[s0:s1]
        d_s = (s1 - s0) * dt
        e_j = seg.sum() * 1e-6 * v * dt
        # 150 MHz busy-wait baseline: the firmware idles 0.5 s right before
        # each burst; skip the edges. "low" is the 12 MHz gap after it.
        pre = i_ua[max(0, s0 - int(0.45 * fs)):max(0, s0 - int(0.02 * fs))]
        post = i_ua[s1 + int(0.1 * fs):s1 + int(1.5 * fs)]
        busy = float(np.median(pre)) if len(pre) > 100 else float("nan")
        low = float(np.median(post)) if len(post) > 100 else float("nan")
        per.append(dict(start_s=round(s0 * dt, 3), burst_ms=d_s * 1000, energy_j=e_j,
                        net_j=e_j - busy * 1e-6 * v * d_s,
                        mean_ua=float(seg.mean()), busy_ua=busy, low_ua=low))

    a0, b0 = full[0]
    burst = i_ua[a0:b0]
    dur = float(np.mean([p["burst_ms"] for p in per])) / 1000
    e_burst = float(np.mean([p["energy_j"] for p in per]))
    e_net = float(np.mean([p["net_j"] for p in per]))
    busy_ua = float(np.nanmean([p["busy_ua"] for p in per]))
    sleep_ua = float(np.nanmean([p["low_ua"] for p in per]))
    e_op = np.array([p["energy_j"] for p in per]) / a.ops * 1e6
    e_op_net = np.array([p["net_j"] for p in per]) / a.ops * 1e6

    # Spectrum of the mean-removed burst current.
    x = burst - burst.mean()
    nper = min(len(x), int(fs * 2))                       # 0.5 Hz resolution
    f, pxx = signal.welch(x, fs=fs, nperseg=nper, detrend="constant")
    band = (f > 2) & (f < 1000)
    f_peak = float(f[band][np.argmax(pxx[band])]) if band.any() else float("nan")
    per_op_ms = dur / a.ops * 1000.0

    r = {
        "label": a.label, "file": os.path.basename(a.csv), "burst_source": source,
        "fs_hz": round(fs), "ops": a.ops, "voltage_v": a.voltage,
        "burst_ms": round(dur * 1000, 2), "per_op_ms": round(per_op_ms, 3),
        "burst_mean_ma": round(burst.mean() / 1000, 3),
        "burst_peak_ma": round(float(np.percentile(burst, 99.9)) / 1000, 3),
        "busy_idle_150mhz_ma": round(busy_ua / 1000, 3),
        "low_gap_12mhz_ma": round(sleep_ua / 1000, 3),
        "bursts_used": len(per),
        "burst_energy_mj": round(e_burst * 1e3, 3),
        "energy_per_op_uj": round(float(e_op.mean()), 2),
        "energy_per_op_uj_sd": round(float(e_op.std(ddof=1)), 2) if len(per) > 1 else None,
        "net_energy_per_op_uj": round(float(e_op_net.mean()), 2),
        "net_energy_per_op_uj_sd": round(float(e_op_net.std(ddof=1)), 2) if len(per) > 1 else None,
        "spectral_peak_hz": round(f_peak, 2),
        "spectral_period_ms": round(1000 / f_peak, 3) if f_peak > 0 else None,
        "windows_found": len(wins),
        "per_burst": [{k: (round(x, 4) if isinstance(x, float) else x) for k, x in p.items()}
                      for p in per],
    }

    os.makedirs(a.out, exist_ok=True)
    base = os.path.join(a.out, a.label)
    with open(base + ".json", "w") as fh:
        json.dump(r, fh, indent=2)
    np.savez_compressed(base + "_psd.npz", f=f, pxx=pxx)

    try:
        import matplotlib
        matplotlib.use("Agg")
        import matplotlib.pyplot as plt
        fig, ax = plt.subplots(3, 1, figsize=(11, 10))
        step = max(1, len(i_ua) // 200000)
        ax[0].plot(t_ms[::step] / 1000, i_ua[::step] / 1000, lw=0.4)
        for s0, s1 in full:
            ax[0].axvspan(t_ms[s0] / 1000, t_ms[s1 - 1] / 1000, color="tab:orange", alpha=0.2)
        ax[0].set(xlabel="time (s)", ylabel="current (mA)",
                  title="%s: %.1f uJ/op (net %.1f), %.3f ms/op"
                  % (a.label, r["energy_per_op_uj"], r["net_energy_per_op_uj"], per_op_ms))
        ax[1].semilogy(f, pxx, lw=0.6)
        ax[1].axvline(f_peak, color="tab:red", ls="--", lw=0.8)
        ax[1].set(xlabel="frequency (Hz)", ylabel="PSD (uA^2/Hz)", xlim=(0, 1000),
                  title="burst current spectrum, peak %.2f Hz" % f_peak)
        ff, tt, sxx = signal.spectrogram(x, fs=fs, nperseg=min(len(x), int(0.2 * fs)))
        ax[2].pcolormesh(tt, ff, 10 * np.log10(sxx + 1e-12), shading="auto")
        ax[2].set(xlabel="time in burst (s)", ylabel="frequency (Hz)", ylim=(0, 1000), title="spectrogram of the first burst")
        fig.tight_layout()
        fig.savefig(base + ".png", dpi=120)
    except Exception as e:                       # plot is optional
        print("plot skipped:", e)

    for k, val in r.items():
        if k != "per_burst":
            print("%-26s %s" % (k, val))
    for p in per:
        print("  burst @%7.2fs  %8.1f ms  %7.1f uJ/op  net %7.1f uJ/op"
              % (p["start_s"], p["burst_ms"], p["energy_j"] / a.ops * 1e6, p["net_j"] / a.ops * 1e6))
    print("-> %s.{json,png,_psd.npz}" % base)
    return 0


if __name__ == "__main__":
    sys.exit(main())
