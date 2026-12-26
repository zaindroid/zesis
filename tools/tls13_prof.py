"""Summarise the handshake profile (T,prof / T,pf lines from TLS13_PROF=1 firmware).

usage: tls13_prof.py <serial_log.txt> [<out.csv>]
Per configuration and side: ms per handshake for every wrapped function
(inclusive), calls per handshake, the side's total handshake time (T,hs) and the
part not inside any wrapped function (total - outermost wrapped calls).
"""
import collections, csv, statistics as st, sys
HZ = 150e6
L = [l.replace("\x00", "").split("\t")[-1].strip()
     for l in open(sys.argv[1], "rb").read().decode(errors="replace").splitlines()]
tot = collections.defaultdict(list)          # (cfg, side) -> ms per handshake
for l in L:
    if l.startswith("T,hs,") and ",rc=0," in l:
        f = l.split(","); d = dict(x.split("=", 1) for x in f[5:] if "=" in x)
        tot[(f[3], "client")].append(int(d["cli_cyc"]) / HZ * 1e3)
        tot[(f[3], "server")].append(int(d["srv_cyc"]) / HZ * 1e3)
fn = collections.defaultdict(lambda: [0, 0, 0])   # (cfg, side, fn) -> cyc, calls, n
top = collections.defaultdict(lambda: [0, 0])
n_cur = {}
for l in L:
    f = l.split(",")
    if l.startswith("T,prof,"):
        cfg, side = f[3], f[4]; n = int(f[5].split("=")[1]); n_cur[(cfg, side)] = n
        top[(cfg, side)][0] += int(f[6].split("=")[1]); top[(cfg, side)][1] += n
    elif l.startswith("T,pf,"):
        cfg, side, name = f[3], f[4], f[5]
        a = fn[(cfg, side, name)]
        a[0] += int(f[7].split("=")[1]); a[1] += int(f[6].split("=")[1]); a[2] += n_cur[(cfg, side)]
rows = []
cfgs = list(dict.fromkeys(k[0] for k in top))
for cfg in cfgs:
    for side in ("client", "server"):
        T = st.mean(tot[(cfg, side)]); tp, tn = top[(cfg, side)]
        topms = tp / tn / HZ * 1e3
        print("\n== %s  %s   total %.1f ms   inside wrapped calls %.1f   outside %.1f" % (cfg, side, T, topms, T - topms))
        rows.append(dict(config=cfg, side=side, item="TOTAL", calls_per_hs="", ms_per_hs=round(T, 3)))
        rows.append(dict(config=cfg, side=side, item="outside_wrapped", calls_per_hs="", ms_per_hs=round(T - topms, 3)))
        for (c, s, name), (cy, calls, n) in sorted(fn.items(), key=lambda kv: -kv[1][0]):
            if c != cfg or s != side: continue
            ms = cy / n / HZ * 1e3
            if ms >= 0.05: print("   %-24s %7.2f ms  %6.1f calls" % (name, ms, calls / n))
            rows.append(dict(config=cfg, side=side, item=name, calls_per_hs=round(calls / n, 2), ms_per_hs=round(ms, 3)))
if len(sys.argv) > 2:
    with open(sys.argv[2], "w", newline="") as fh:
        w = csv.DictWriter(fh, fieldnames=list(rows[0])); w.writeheader(); w.writerows(rows)
    print("->", sys.argv[2])
