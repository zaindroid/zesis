#!/usr/bin/env python3
"""Energy per TLS 1.3 handshake for codebase/projects/tls13_mcxn947 built
with -DTLS13_ENERGY=1.

Inputs
  * a PPK2 capture from ppk2_capture.py --npz (current in uA at 100 kHz plus
    the host time of its first sample)
  * the board's serial log from serial_log.py (host-timestamped lines)

Firmware framing (main.c, energy mode), all at 150 MHz unless noted:
    1 s at 12 MHz (separator)
    [200 ms busy-wait baseline + 20 ms UART drain]
    for each of HS_REPS handshakes:
        30 ms at 12 MHz
        [handshake: wolfSSL_new x2, set_groups, connect/accept loop]
        30 ms at 12 MHz
        [data check, free, status line, UART drain]
The 12 MHz gaps draw ~2.5 mA against ~14 mA, so the 150 MHz blocks are found
from the current alone; within one configuration the handshakes are blocks
1, 3, 5, ... after the baseline block. Each configuration section is named
by the T,hs lines whose host arrival time falls inside it, and each block is
checked against that handshake's DWT cycle count (client + server).

Energy = integral of I * V over the block (V given, default 3.3 V). The
"above baseline" figure subtracts the 150 MHz busy-wait current of the same
section; it isolates the arithmetic cost and is not what a battery sees.

Usage
  python ppk_tls13.py capture.npz serial.txt [--voltage 3.3] [--out results/tls13]
"""
import argparse
import collections
import csv
import json
import os
import re
import statistics as st

import numpy as np

CORE_HZ = 150e6
HS = re.compile(r"T,hs,(\d+),([\w+@]+),(\d+),rc=(-?\d+),.*?cli_cyc=(\d+),srv_cyc=(\d+),"
                r"c2s=(\d+),s2c=(\d+),.*?heap_peak=(\d+),group=([\w]+)")


def find_blocks(cur, fs, thr_ua):
    k = max(1, int(0.001 * fs))
    sm = np.convolve(cur, np.ones(k) / k, mode="same")
    act = sm > thr_ua
    d = np.diff(act.astype(np.int8))
    st_ = list(np.flatnonzero(d == 1) + 1)
    en = list(np.flatnonzero(d == -1) + 1)
    if act[0]:
        st_.insert(0, 0)
    if act[-1]:
        en.append(len(act))
    return [(s, e) for s, e in zip(st_, en) if e - s > 0.005 * fs]


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("npz")
    ap.add_argument("serial")
    ap.add_argument("--voltage", type=float, default=3.3)
    ap.add_argument("--reps", type=int, default=10)
    ap.add_argument("--thr-ma", type=float, default=8.0)
    ap.add_argument("--out", default="results/tls13")
    a = ap.parse_args()

    z = np.load(a.npz)
    cur = z["current_ua"].astype(np.float64)
    fs = float(z["fs"])
    t0 = float(z["t0_epoch"])
    V = a.voltage

    lines = []
    for raw in open(a.serial, "rb").read().decode(errors="replace").splitlines():
        if "\t" not in raw:
            continue
        ts, txt = raw.split("\t", 1)
        m = HS.search(txt)
        if m:
            lines.append((float(ts), m))

    blocks = find_blocks(cur, fs, a.thr_ma * 1000)
    # Sections: runs of blocks separated by low gaps of >= 0.8 s.
    sections, curs = [], []
    for b in blocks:
        if curs and (b[0] - curs[-1][1]) > 0.8 * fs:
            sections.append(curs)
            curs = []
        curs.append(b)
    if curs:
        sections.append(curs)

    per = collections.OrderedDict()
    skipped = collections.Counter()
    for sec in sections:
        want = 1 + 2 * a.reps
        if len(sec) < want:
            skipped["short_section"] += 1
            continue
        t_lo = t0 + sec[0][0] / fs
        t_hi = t0 + sec[-1][1] / fs + 0.5
        hs = [m for ts, m in lines if t_lo <= ts <= t_hi]
        reps = {int(m.group(3)): m for m in hs}
        names = {m.group(2) for m in hs}
        if len(names) != 1 or len(reps) != a.reps:
            skipped["unmatched_section"] += 1
            continue
        b0 = sec[0]
        trim = int(0.02 * fs)
        base_ua = cur[b0[0] + trim:b0[1] - trim].mean()
        for r in range(a.reps):
            s, e = sec[1 + 2 * r]
            m = reps[r]
            if m.group(4) != "0":
                skipped["rc"] += 1
                continue
            dur_s = (e - s) / fs
            cyc_s = (int(m.group(5)) + int(m.group(6))) / CORE_HZ
            if abs(dur_s - cyc_s) > 0.01 + 0.05 * cyc_s:   # block must be this handshake
                skipped["duration_mismatch"] += 1
                continue
            q_uc = cur[s:e].sum() / fs                     # charge in uC
            e_uj = q_uc * V
            net_uj = (q_uc - base_ua * dur_s) * V
            per.setdefault(m.group(2), []).append(dict(
                group=m.group(10), e_uj=e_uj, net_uj=net_uj, dur_ms=dur_s * 1e3,
                cyc_ms=cyc_s * 1e3, mean_ma=cur[s:e].mean() / 1000, base_ma=base_ua / 1000,
                c2s=int(m.group(7)), s2c=int(m.group(8)), heap=int(m.group(9))))

    os.makedirs(a.out, exist_ok=True)
    rows = []
    print("%-27s %3s %9s %8s %9s %8s %8s %7s %7s" % (
        "config", "n", "E_mJ_med", "E_sd", "net_mJ", "dur_ms", "cyc_ms", "I_mA", "base"))
    for name, v in per.items():
        E = [x["e_uj"] / 1000 for x in v]
        N = [x["net_uj"] / 1000 for x in v]
        row = dict(config=name, group=v[0]["group"], n=len(v),
                   energy_mJ_median=round(st.median(E), 3), energy_mJ_mean=round(st.mean(E), 3),
                   energy_mJ_sd=round(st.pstdev(E), 3),
                   energy_above_busywait_mJ_median=round(st.median(N), 3),
                   block_ms_median=round(st.median(x["dur_ms"] for x in v), 2),
                   cycles_ms_median=round(st.median(x["cyc_ms"] for x in v), 2),
                   current_mA_mean=round(st.mean(x["mean_ma"] for x in v), 2),
                   busywait_mA=round(st.mean(x["base_ma"] for x in v), 2),
                   c2s_bytes=v[0]["c2s"], s2c_bytes=v[0]["s2c"], heap_peak_bytes=v[0]["heap"],
                   voltage_V=V)
        rows.append(row)
        print("%-27s %3d %9.2f %8.2f %9.2f %8.1f %8.1f %7.2f %7.2f" % (
            name, row["n"], row["energy_mJ_median"], row["energy_mJ_sd"],
            row["energy_above_busywait_mJ_median"], row["block_ms_median"],
            row["cycles_ms_median"], row["current_mA_mean"], row["busywait_mA"]))
    print("sections=%d skipped=%s" % (len(sections), dict(skipped)))

    base = os.path.splitext(os.path.basename(a.npz))[0]
    csv_path = os.path.join(a.out, base + "_summary.csv")
    with open(csv_path, "w", newline="", encoding="utf-8") as fh:
        w = csv.DictWriter(fh, fieldnames=list(rows[0].keys()))
        w.writeheader()
        w.writerows(rows)
    json.dump(dict(per=per, skipped=skipped, npz=a.npz, serial=a.serial, voltage=V),
              open(os.path.join(a.out, base + "_detail.json"), "w"), indent=1)
    print("->", csv_path)

    # Figure: one section of the trace + energy per configuration.
    import matplotlib
    matplotlib.use("Agg")
    import matplotlib.pyplot as plt
    fig, (ax1, ax2) = plt.subplots(2, 1, figsize=(10, 7.5))
    good = [s for s in sections if len(s) >= 1 + 2 * a.reps]
    if good:
        sec = good[min(3, len(good) - 1)]
        s0 = max(0, sec[0][0] - int(0.2 * fs))
        s1 = min(len(cur), sec[-1][1] + int(0.2 * fs))
        dec = 10
        x = np.arange(s0, s1, dec) / fs - s0 / fs
        ax1.plot(x, cur[s0:s1:dec] / 1000, lw=0.6, color="#2a6f97")
        for r in range(a.reps):
            s, e = sec[1 + 2 * r]
            ax1.axvspan((s - s0) / fs, (e - s0) / fs, color="#f4a261", alpha=0.3, lw=0)
        ax1.set_xlabel("time in section (s)")
        ax1.set_ylabel("current (mA)")
        ax1.set_title("One configuration in the trace: baseline block, then %d handshakes (shaded)" % a.reps)
    names = [r["config"] for r in rows]
    ax2.barh(names, [r["energy_mJ_median"] for r in rows], color="#2a6f97")
    for i, r in enumerate(rows):
        ax2.text(r["energy_mJ_median"], i, " %.2f mJ" % r["energy_mJ_median"], va="center", fontsize=8)
    ax2.invert_yaxis()
    ax2.set_xlabel("energy per handshake, client + server (mJ, median)")
    fig.tight_layout()
    png = os.path.join(a.out, base + ".png")
    fig.savefig(png, dpi=110)
    print("->", png)


if __name__ == "__main__":
    main()
