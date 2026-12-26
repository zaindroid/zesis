"""Map PC samples (T,pcs / T,pc lines, TLS13_PROF firmware) to functions.

usage: tls13_pcprof.py <serial_log.txt> <firmware.elf> [<out.csv>]
Each 64-byte bucket is credited to the function that contains its midpoint
(nm -S); ms per handshake = samples / hz / handshakes. Sampling at 20 kHz.
"""
import bisect, collections, csv, os, subprocess, sys
# arm-none-eabi-nm from PATH, or set ARM_NM to its full path
NM = os.environ.get("ARM_NM", "arm-none-eabi-nm")
syms = []
for l in subprocess.run([NM, "-S", "-n", "-C", sys.argv[2]], capture_output=True, text=True).stdout.splitlines():
    p = l.split()
    if len(p) >= 4 and p[2] in "TtWw":
        syms.append((int(p[0], 16), int(p[1], 16), p[3]))
starts = [s[0] for s in syms]
def fn_of(a):
    i = bisect.bisect_right(starts, a) - 1
    if i >= 0 and syms[i][0] <= a < syms[i][0] + max(syms[i][1], 1): return syms[i][2]
    return "?%x" % a
L = [l.replace("\x00", "").split("\t")[-1].strip()
     for l in open(sys.argv[1], "rb").read().decode(errors="replace").splitlines()]
hz, nrun = 20000, collections.Counter()
acc = collections.defaultdict(collections.Counter)  # (cfg, side) -> fn -> samples
names = {}
for l in L:
    f = l.split(",")
    if l.startswith("T,pcs,"):
        names[f[2]] = f[3]; nrun[(f[3], f[4])] += int(f[5].split("=")[1])
    elif l.startswith("T,pc,") and len(f) == 6:
        cfg = names.get(f[2])
        if cfg: acc[(cfg, f[3])][fn_of(int(f[4], 16) + 32)] += int(f[5])
rows = []
for (cfg, side), c in acc.items():
    n = nrun[(cfg, side)]; tot = sum(c.values())
    print("\n== %s %s  %.1f ms sampled per handshake" % (cfg, side, tot / hz / n * 1e3))
    for name, k in c.most_common(28):
        print("   %-40s %7.2f ms" % (name[:40], k / hz / n * 1e3))
    for name, k in c.items():
        rows.append(dict(config=cfg, side=side, function=name, ms_per_hs=round(k / hz / n * 1e3, 3)))
if len(sys.argv) > 3:
    with open(sys.argv[3], "w", newline="") as fh:
        w = csv.DictWriter(fh, fieldnames=list(rows[0])); w.writeheader(); w.writerows(rows)
    print("->", sys.argv[3])
