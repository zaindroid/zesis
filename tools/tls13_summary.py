"""Summarise TLS 1.3 handshake logs from codebase/projects/tls13_mcxn947.

usage: tls13_summary.py <serial_log.txt> [<out.csv>]

Reads the T,hs / T,ctx / T,cfg lines the firmware prints and reports, per
configuration: handshakes, failures, median client and server time (DWT
cycles at 150 MHz), server spread, bytes per direction, peak heap during the
handshake, heap held by the CTX (certificate and key), and peak stack.
"""
import collections
import csv
import statistics as st
import sys

CORE_HZ = 150e6


def parse(path):
    lines = open(path, "rb").read().decode(errors="replace").splitlines()
    hs = collections.OrderedDict()
    bad = collections.Counter()
    stack, ctx = {}, {}
    # keep only the output of the last firmware boot (a log may start
    # before a flash and catch the previous image)
    clean = [l.replace("\x00", "").split("\t")[-1].strip() for l in lines]
    last = max([i for i, l in enumerate(clean) if l.startswith("T,boot")], default=0)
    for line in clean[last:]:
        f = line.split(",")
        if line.startswith("T,hs,") and len(f) > 6:
            d = dict(x.split("=", 1) for x in f[5:] if "=" in x)
            if d.get("rc") != "0":
                bad[f[3]] += 1
                continue
            hs.setdefault(f[3], []).append(d)
        elif line.startswith("T,cfg,") and "stack_peak=" in line:
            stack[f[3]] = int(line.split("stack_peak=")[1])
        elif line.startswith("T,ctx,") and "heap_after_ctx=" in line:
            ctx[f[3]] = int(line.split("heap_after_ctx=")[1])
    rows = []
    for name, v in hs.items():
        cli = [int(x["cli_cyc"]) / CORE_HZ * 1e3 for x in v]
        srv = [int(x["srv_cyc"]) / CORE_HZ * 1e3 for x in v]
        tot = [a + b for a, b in zip(cli, srv)]
        rows.append({
            "config": name, "group": v[0]["group"], "suite": v[0]["suite"],
            "n": len(v), "failed": bad.get(name, 0),
            "client_ms_median": round(st.median(cli), 2),
            "server_ms_median": round(st.median(srv), 2),
            "total_ms_median": round(st.median(tot), 2),
            "server_ms_sd": round(st.pstdev(srv), 2),
            "total_ms_p95": round(sorted(tot)[max(0, int(0.95 * len(tot) + 0.5) - 1)], 2),
            "c2s_bytes": int(v[0]["c2s"]), "s2c_bytes": int(v[0]["s2c"]),
            "heap_peak_bytes": int(v[0]["heap_peak"]),
            "ctx_heap_bytes": ctx.get(name, ""),
            "stack_peak_bytes": stack.get(name, ""),
        })
    for name in bad:
        if name not in hs:
            rows.append({"config": name, "n": 0, "failed": bad[name]})
    return rows


def main():
    rows = parse(sys.argv[1])
    print("%-27s %4s %4s %8s %8s %8s %7s %6s %6s %7s" % (
        "config", "n", "bad", "cli_ms", "srv_ms", "tot_ms", "srv_sd", "c2s", "s2c", "heapKB"))
    for r in rows:
        if not r.get("n"):
            print("%-27s %4d %4d  (all failed)" % (r["config"], 0, r["failed"]))
            continue
        print("%-27s %4d %4d %8.1f %8.1f %8.1f %7.1f %6d %6d %7.1f" % (
            r["config"], r["n"], r["failed"], r["client_ms_median"], r["server_ms_median"],
            r["total_ms_median"], r["server_ms_sd"], r["c2s_bytes"], r["s2c_bytes"],
            r["heap_peak_bytes"] / 1024))
    if len(sys.argv) > 2:
        keys = list(next(r for r in rows if r.get("n")).keys())
        with open(sys.argv[2], "w", newline="", encoding="utf-8") as fh:
            w = csv.DictWriter(fh, fieldnames=keys)
            w.writeheader()
            for r in rows:
                w.writerow({k: r.get(k, "") for k in keys})
        print("->", sys.argv[2])


if __name__ == "__main__":
    main()
