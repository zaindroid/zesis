"""Summarise the PQC operation matrix (pqc_matrix_mcxn947 firmware) from a serial log.

usage: matrix_summary.py <serial_log> [<out.csv>] [--build c|asm]

Per operation, over all rounds (bursts) in the log:
  ops        total operations
  ms_mean    total cycles / total ops at 150 MHz (includes the loop overhead, < 0.1 %)
  ms_min / ms_max  fastest / slowest single operation
  ms_sd      pooled standard deviation of single operations
  burst_cv   variation of the per-burst mean between rounds (drift), percent
  stack_B / heap_B  maximum over rounds
Also prints the cross-library check summary.
"""
import csv
import math
import re
import statistics as st
import sys
from collections import defaultdict

HZ = 150e6


def lines(path):
    for raw in open(path, encoding="utf-8", errors="replace"):
        raw = raw.replace("\x00", "").rstrip("\r\n")
        if "\t" in raw:
            raw = raw.split("\t", 1)[1]
        yield raw


def parse(path):
    ops = defaultdict(list)
    xc = {}
    for l in lines(path):
        if l.startswith("M,boot,"):           # keep only the last boot's output
            ops.clear(); xc.clear(); continue
        if l.startswith("M,xcheck,"):
            p = l.split(",")
            xc[p[2]] = dict(kv.split("=", 1) for kv in p[3:] if "=" in kv)
        elif l.startswith("M,op,"):
            p = l.split(",")
            try:
                d = dict(kv.split("=", 1) for kv in p[5:] if "=" in kv)
                d = {k: (int(v, 16) if k == "chk" else int(v)) for k, v in d.items()}
            except ValueError:
                continue
            d["round"], d["idx"], d["name"] = int(p[2]), int(p[3]), p[4]
            ops[p[4]].append(d)
    return ops, xc


def summarise(ops):
    out = []
    for name, bursts in ops.items():
        n = sum(b["ops"] for b in bursts)
        cyc = sum(b["cycles"] for b in bursts)
        mean = cyc / n
        # pooled sd: combine per-burst (n, mean, sd)
        ss = 0.0
        for b in bursts:
            bm = b["cycles"] / b["ops"]
            ss += b["ops"] * (b["sd"] ** 2 + (bm - mean) ** 2)
        sd = math.sqrt(ss / n)
        bmeans = [b["cycles"] / b["ops"] for b in bursts]
        cv = (st.pstdev(bmeans) / st.mean(bmeans) * 100) if len(bmeans) > 1 else 0.0
        lib, alg, op = name.split("_", 2)
        out.append(dict(
            name=name, lib=lib, alg=alg, op=op, bursts=len(bursts), ops=n,
            ms_mean=round(mean / HZ * 1e3, 4), ms_min=round(min(b["min"] for b in bursts) / HZ * 1e3, 4),
            ms_max=round(max(b["max"] for b in bursts) / HZ * 1e3, 4), ms_sd=round(sd / HZ * 1e3, 4),
            burst_cv_pct=round(cv, 3), stack_B=max(b["stack"] for b in bursts),
            heap_B=max(b["heap"] for b in bursts),
            rc=next((b["rc"] for b in bursts if b["rc"]), 0)))
    return out


def main():
    a = [x for x in sys.argv[1:] if not x.startswith("--")]
    ops, xc = parse(a[0])
    rows = summarise(ops)
    bad = {k: v for k, v in xc.items() if v.get("fail", "0/").split("/")[0] != "0"}
    print("cross-checks: %d, failing: %d %s" % (len(xc), len(bad), list(bad) if bad else ""))
    print("%-30s %6s %7s %10s %9s %9s %9s %7s %7s %7s %4s" % (
        "op", "bursts", "ops", "ms_mean", "ms_min", "ms_max", "ms_sd", "cv%", "stack", "heap", "rc"))
    for r in rows:
        print("%-30s %6d %7d %10.3f %9.3f %9.3f %9.3f %7.2f %7d %7d %4d" % (
            r["name"], r["bursts"], r["ops"], r["ms_mean"], r["ms_min"], r["ms_max"], r["ms_sd"],
            r["burst_cv_pct"], r["stack_B"], r["heap_B"], r["rc"]))
    if len(a) > 1:
        with open(a[1], "w", newline="") as f:
            w = csv.DictWriter(f, fieldnames=list(rows[0].keys()))
            w.writeheader()
            w.writerows(rows)
        print("->", a[1])


if __name__ == "__main__":
    main()
