#!/usr/bin/env python3
"""Energy per operation for the pqc_energy_mcxn947 suite firmware (suite.c).

Inputs
  * a PPK2 capture from ppk2_capture.py --npz (current in uA at 100 kHz plus
    the host time of its first sample)
  * the board's serial log from serial_log.py (host-timestamped lines)

The firmware runs each operation as one block at 150 MHz:
    0.5 s busy-wait baseline -> burst of `ops` operations lasting `cycles`
    -> status line -> untimed setup of the next op
separated by 1 s at 12 MHz (~2.5 mA vs >=13 mA), so blocks are found from
the current alone. Each S,op line is matched to the block whose expected
burst end (block start + 0.5 s + cycles/150 MHz) is closest to the line's
arrival time. Energy uses the mean current inside the burst window (2 ms
trimmed at each edge) times the exact burst duration from the cycle counter.

Usage
  python ppk_suite.py capture.npz serial.txt [--voltage 3.3] [--out results/energy]
"""
import argparse
import csv
import json
import os
import re
import sys

import numpy as np
from scipy import signal

CORE_HZ = 150e6
BASELINE_S = 0.5
# S,op lines (pqc_energy_mcxn947) and M,op lines (pqc_matrix_mcxn947, which
# adds min/max/sd/stack/heap between cycles and rc)
LINE = re.compile(r"[SM],op,(\d+),(\d+),([\w]+),ops=(\d+),cycles=(\d+),(?:[a-z]+=-?\d+,)*rc=(-?\d+),chk=([0-9a-f ]+)")


def otsu(x, bins=256):
    h, e = np.histogram(x, bins=bins)
    c = (e[:-1] + e[1:]) / 2
    w = np.cumsum(h); m = np.cumsum(h * c)
    w1 = w[-1] - w
    ok = (w > 0) & (w1 > 0)
    b = np.zeros_like(c, dtype=float)
    b[ok] = (m[-1] * w[ok] / w[-1] - m[ok]) ** 2 / (w[ok] * w1[ok])
    return c[np.argmax(b)]


def blocks(cur, fs):
    k = max(1, int(0.001 * fs))
    sm = np.convolve(cur, np.ones(k) / k, mode="same")
    thr = otsu(sm[:: max(1, len(sm) // 2_000_000)])
    act = sm > thr
    d = np.diff(act.astype(np.int8))
    st = list(np.flatnonzero(d == 1) + 1)
    en = list(np.flatnonzero(d == -1) + 1)
    if act[0]:
        st.insert(0, 0)
    if act[-1]:
        en.append(len(act))
    out = [(s, e) for s, e in zip(st, en) if e - s > 0.3 * fs]
    return out, thr


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("npz")
    ap.add_argument("serial")
    ap.add_argument("--voltage", type=float, default=3.3)
    ap.add_argument("--out", default="results/energy")
    ap.add_argument("--label", default=None)
    a = ap.parse_args()

    z = np.load(a.npz)
    cur = z["current_ua"].astype(np.float64)
    fs = float(z["fs"])
    t0 = float(z["t0_epoch"])
    v = a.voltage
    label = a.label or os.path.splitext(os.path.basename(a.npz))[0]

    lines, boots = [], []
    for raw in open(a.serial, encoding="utf-8", errors="replace"):
        if "\t" not in raw:
            continue
        ts, text = raw.rstrip("\n").split("\t", 1)
        if "S,boot" in text or "M,boot" in text:
            boots.append(float(ts) - t0)
        m = LINE.search(text)
        if m:
            cyc, idx, name, ops, cycles, rc, chk = m.groups()
            lines.append(dict(t=float(ts) - t0, cycle=int(cyc), idx=int(idx), name=name,
                              ops=int(ops), cycles=int(cycles), rc=int(rc), chk=chk))
    # Analyse only from the last suite boot before the first op line: anything
    # earlier is another firmware or a power-up transient.
    first_op = min((L["t"] for L in lines), default=0.0)
    start_s = max([b for b in boots if b <= first_op] or [first_op - 4.0])
    start_s = max(0.0, start_s - 0.5)
    off = int(start_s * fs)
    blk, thr = blocks(cur[off:], fs)
    blk = [(s_ + off, e_ + off) for s_, e_ in blk]
    print("analysing from t=%.1f s (suite boot)" % start_s)
    print("blocks found: %d   serial op lines: %d   gap/active threshold %.2f mA"
          % (len(blk), len(lines), thr / 1000))

    rows, used = [], set()
    for L in lines:
        dur = L["cycles"] / CORE_HZ
        best, berr = None, 1e9
        for bi, (s, e) in enumerate(blk):
            err = abs(L["t"] - (s / fs + BASELINE_S + dur))
            if err < berr:
                best, berr = bi, err
        if best is None or berr > 0.4 or best in used:
            continue
        used.add(best)
        s, e = blk[best]
        b0 = s + int(BASELINE_S * fs)
        b1 = b0 + int(dur * fs)
        trim = int(0.002 * fs)
        if b1 - trim > len(cur):
            continue
        win = cur[b0 + trim:b1 - trim]
        base = cur[s + int(0.05 * fs):s + int(0.45 * fs)]
        i_mean, i_base = float(win.mean()), float(np.median(base))
        e_tot = i_mean * 1e-6 * v * dur
        e_net = (i_mean - i_base) * 1e-6 * v * dur
        # spectrum check: strongest line vs the op repetition rate
        f_op = L["ops"] / dur
        x = win - win.mean()
        nper = min(len(x), int(fs))
        f, p = signal.welch(x, fs=fs, nperseg=nper)
        band = (f > max(0.5, 0.5 * f_op)) & (f < 5000)
        f_pk = float(f[band][np.argmax(p[band])]) if band.any() else float("nan")
        rows.append(dict(
            cycle=L["cycle"], idx=L["idx"], op=L["name"], ops=L["ops"],
            ms_per_op=dur / L["ops"] * 1e3, burst_s=dur, rc=L["rc"],
            i_burst_ma=i_mean / 1e3, i_base_ma=i_base / 1e3,
            uj_per_op=e_tot / L["ops"] * 1e6, net_uj_per_op=e_net / L["ops"] * 1e6,
            f_op_hz=f_op, f_peak_hz=f_pk, align_err_ms=berr * 1e3,
            block_start_s=s / fs))

    if not rows:
        print("nothing matched")
        return 1
    os.makedirs(a.out, exist_ok=True)
    base_path = os.path.join(a.out, label)
    with open(base_path + "_bursts.csv", "w", newline="") as fh:
        w = csv.DictWriter(fh, fieldnames=list(rows[0].keys()))
        w.writeheader()
        for r in rows:
            w.writerow({k: (round(x, 5) if isinstance(x, float) else x) for k, x in r.items()})

    order = []
    for r in rows:
        if r["op"] not in order:
            order.append(r["op"])
    summ = []
    print("\n%-28s %3s %9s %11s %9s %11s %9s %8s %4s"
          % ("operation", "n", "ms/op", "uJ/op", "sd", "net uJ/op", "sd", "I mA", "rc"))
    for op in order:
        rr = [r for r in rows if r["op"] == op]
        u = np.array([r["uj_per_op"] for r in rr])
        nn = np.array([r["net_uj_per_op"] for r in rr])
        ms = np.array([r["ms_per_op"] for r in rr])
        rc = next((r["rc"] for r in rr if r["rc"] != 0), 0)
        s1 = float(u.std(ddof=1)) if len(u) > 1 else float("nan")
        s2 = float(nn.std(ddof=1)) if len(nn) > 1 else float("nan")
        summ.append(dict(op=op, n=len(rr), ms_per_op=float(ms.mean()),
                         uj_per_op=float(u.mean()), uj_per_op_sd=s1,
                         net_uj_per_op=float(nn.mean()), net_uj_per_op_sd=s2,
                         i_burst_ma=float(np.mean([r["i_burst_ma"] for r in rr])),
                         i_base_ma=float(np.mean([r["i_base_ma"] for r in rr])),
                         rc=rc))
        print("%-28s %3d %9.3f %11.2f %9.2f %11.2f %9.2f %8.2f %4d"
              % (op, len(rr), ms.mean(), u.mean(), s1, nn.mean(), s2,
                 summ[-1]["i_burst_ma"], rc))
    with open(base_path + "_summary.json", "w") as fh:
        json.dump(dict(capture=os.path.basename(a.npz), serial=os.path.basename(a.serial),
                       voltage_v=v, fs_hz=fs, ops=summ), fh, indent=2)

    try:
        import matplotlib
        matplotlib.use("Agg")
        import matplotlib.pyplot as plt
        fig, ax = plt.subplots(2, 1, figsize=(13, 9))
        step = max(1, len(cur) // 300_000)
        t = np.arange(len(cur))[::step] / fs
        ax[0].plot(t, cur[::step] / 1e3, lw=0.3)
        for r in rows:
            x0 = r["block_start_s"] + BASELINE_S
            ax[0].axvspan(x0, x0 + r["burst_s"], color="tab:orange", alpha=0.15)
        ax[0].set(xlabel="time (s)", ylabel="mA", title="%s: %d bursts matched" % (label, len(rows)))
        names = [s_["op"] for s_ in summ]
        vals = [s_["uj_per_op"] for s_ in summ]
        nets = [s_["net_uj_per_op"] for s_ in summ]
        y = np.arange(len(names))
        ax[1].barh(y - 0.2, vals, 0.4, label="total")
        ax[1].barh(y + 0.2, nets, 0.4, label="above 150 MHz baseline")
        ax[1].set_yticks(y); ax[1].set_yticklabels(names, fontsize=8)
        ax[1].set_xscale("log"); ax[1].invert_yaxis()
        ax[1].set(xlabel="energy per operation (uJ, log)"); ax[1].legend()
        fig.tight_layout()
        fig.savefig(base_path + ".png", dpi=110)
    except Exception as ex:
        print("plot skipped:", ex)
    print("\n-> %s_{bursts.csv,summary.json,.png}" % base_path)
    return 0


if __name__ == "__main__":
    sys.exit(main())
