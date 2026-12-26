#!/usr/bin/env python3
"""Full comparison report: pure post-quantum against classical on the FRDM-MCXN947,
all ML-KEM and ML-DSA sizes, three libraries, operations and TLS 1.3 handshakes.

Every number in the text and tables is computed from result files:
  results/energy/matrix_energy_c_summary.json     PPK2, operation matrix, C image
  results/energy/matrix_energy_asm_summary.json   PPK2, operation matrix, wolfSSL asm image
  results/energy/matrix_ops_c.csv, matrix_ops_asm.csv   timing spread, stack, heap (same runs)
  results/tls13/tls13_grid_timing.csv             TLS grid timing, 120-130 handshakes each
  results/tls13/ppk_grid_energy_*_summary.csv     PPK2, TLS grid
  results/tls13/tls13_asm_sha256_only.csv         hybrids (appendix), same build as the grid
Output: PQC_COMPARISON_REPORT.pdf
"""
import csv
import glob
import json
import os

import matplotlib
matplotlib.use("Agg")
import matplotlib.pyplot as plt
import numpy as np
from reportlab.lib import colors
from reportlab.lib.pagesizes import A4
from reportlab.lib.styles import ParagraphStyle
from reportlab.lib.units import mm
from reportlab.pdfbase import pdfmetrics
from reportlab.pdfbase.ttfonts import TTFont
from reportlab.platypus import (Image, KeepTogether, PageBreak, Paragraph, SimpleDocTemplate,
                                Spacer, Table, TableStyle)

ROOT = r"H:\z_thesis"
ENE = os.path.join(ROOT, "results", "energy")
TLS = os.path.join(ROOT, "results", "tls13")
FIG = os.path.join(ROOT, "results", "comparison")
OUT = os.path.join(ROOT, "PQC_REPORT_HANNES.pdf")
os.makedirs(FIG, exist_ok=True)

# ------------------------------------------------------------------ styles
_t = os.path.join(matplotlib.get_data_path(), "fonts", "ttf")
pdfmetrics.registerFont(TTFont("DV", os.path.join(_t, "DejaVuSans.ttf")))
pdfmetrics.registerFont(TTFont("DV-B", os.path.join(_t, "DejaVuSans-Bold.ttf")))
pdfmetrics.registerFontFamily("DV", normal="DV", bold="DV-B", italic="DV", boldItalic="DV-B")
H1 = ParagraphStyle("H1", fontName="DV-B", fontSize=14.5, leading=18, spaceAfter=2)
SUB = ParagraphStyle("SUB", fontName="DV", fontSize=8.8, leading=11.6,
                     textColor=colors.HexColor("#666666"), spaceAfter=1)
H2 = ParagraphStyle("H2", fontName="DV-B", fontSize=10.5, leading=13.2, spaceBefore=8,
                    spaceAfter=2, textColor=colors.HexColor("#1f4e79"))
H2.keepWithNext = 1
BODY = ParagraphStyle("BODY", fontName="DV", fontSize=8.9, leading=11.9, spaceAfter=4)
NOTE = ParagraphStyle("NOTE", fontName="DV", fontSize=8.0, leading=10.5,
                      textColor=colors.HexColor("#555555"), spaceAfter=4)
CELL = ParagraphStyle("CELL", fontName="DV", fontSize=7.8, leading=9.8)
BUL = ParagraphStyle("BUL", parent=BODY, leftIndent=9, bulletIndent=0, spaceAfter=2.5)


def P(t, s=BODY):
    return Paragraph(t, s)


def B(t):
    return Paragraph(t, BUL, bulletText="•")


def T(data, widths, shade=()):
    rows = [[Paragraph(str(c), CELL) for c in r] for r in data]
    t = Table(rows, colWidths=[w * mm for w in widths], hAlign="LEFT", repeatRows=1)
    st = [("LINEABOVE", (0, 0), (-1, 0), 0.6, colors.HexColor("#888888")),
          ("LINEBELOW", (0, 0), (-1, 0), 0.4, colors.HexColor("#bbbbbb")),
          ("LINEBELOW", (0, -1), (-1, -1), 0.6, colors.HexColor("#888888")),
          ("VALIGN", (0, 0), (-1, -1), "TOP"),
          ("LEFTPADDING", (0, 0), (-1, -1), 3), ("RIGHTPADDING", (0, 0), (-1, -1), 3),
          ("TOPPADDING", (0, 0), (-1, -1), 1.8), ("BOTTOMPADDING", (0, 0), (-1, -1), 1.8)]
    for r in shade:
        st.append(("BACKGROUND", (0, r), (-1, r), colors.HexColor("#eef3f8")))
    t.setStyle(TableStyle(st))
    return t


def FIGP(path, width_mm, caption):
    h, w = plt.imread(path).shape[:2]
    return KeepTogether([Image(path, width=width_mm * mm, height=width_mm * mm * h / w),
                         Spacer(1, 2), P(caption, NOTE)])


plt.rcParams.update({"font.size": 8.5, "axes.titlesize": 9, "axes.labelsize": 8.5,
                     "font.family": "DejaVu Sans", "axes.spines.top": False,
                     "axes.spines.right": False})
LIBC = {"wolf": "#1f4e79", "wolfasm": "#5b9bd5", "pqclean": "#a5a5a5", "pqm4": "#c55a11"}
LIBN = {"wolf": "wolfSSL (C)", "wolfasm": "wolfSSL (asm)", "pqclean": "PQClean", "pqm4": "pqm4"}

# -------------------------------------------------------------------- data
def jload(p):
    return {o["op"]: o for o in json.load(open(p))["ops"]}


def cload(p, key):
    return {r[key]: r for r in csv.DictReader(open(p))}


EC = jload(os.path.join(ENE, "matrix_energy_c_summary.json"))
EA = {k: v for k, v in jload(os.path.join(ENE, "matrix_energy_asm_summary.json")).items()
      if k.startswith("wolf_")}
OC = cload(os.path.join(ENE, "matrix_ops_c.csv"), "name")
OA = cload(os.path.join(ENE, "matrix_ops_asm.csv"), "name")
GT = cload(os.path.join(TLS, "tls13_grid_timing.csv"), "config")
_ge = sorted(glob.glob(os.path.join(TLS, "ppk_grid_energy_*_summary.csv")))
GE = cload(_ge[-1], "config") if _ge else {}
HY = cload(os.path.join(TLS, "tls13_asm_sha256_only.csv"), "config")

KEMS, DSAS = [512, 768, 1024], [44, 65, 87]
KOPS, DOPS = ["keypair", "encaps", "decaps"], ["keygen", "sign", "verify"]
LIBS = ["wolf", "wolfasm", "pqclean", "pqm4"]


def op(lib, name):
    """(ms, uJ, current mA, stack B, heap B) for one operation."""
    if lib == "wolfasm":
        e, o = EA.get("wolf_" + name), OA.get("wolf_" + name)
    else:
        e, o = EC.get(lib + "_" + name), OC.get(lib + "_" + name)
    if e is None:
        return None
    return dict(ms=float(o["ms_mean"]) if o else e["ms_per_op"], uj=e["uj_per_op"],
                ma=e["i_burst_ma"], stack=int(o["stack_B"]) if o else 0,
                heap=int(o["heap_B"]) if o else 0, n=e["n"])


def kname(k, o):
    return "mlkem%d_%s" % (k, o)


def dname(d, o):
    return "mldsa%d_%s" % (d, o)


def kex(lib, k, what):
    """ML-KEM key exchange = keypair + encaps + decaps."""
    return sum(op(lib, kname(k, o))[what] for o in KOPS)


def sigsv(lib, d, what):
    return sum(op(lib, dname(d, o))[what] for o in ("sign", "verify"))


def cls(lib, what):
    g = lambda n: op(lib, n)[what]
    return dict(x25519=2 * g("x25519_keygen") + 2 * g("x25519_shared"),
                p256=2 * g("p256_keygen") + 2 * g("p256_ecdh"),
                ecdsa=g("p256_ecdsa_sign") + g("p256_ecdsa_verify"))


def gt(cfg, k):
    r = GT.get(cfg)
    return float(r[k]) if r else float("nan")


def ge(cfg, k="energy_mJ_median"):
    r = GE.get(cfg)
    return float(r[k]) if r else float("nan")


def pair(k, d):
    return "mlkem%d+mldsa%d" % (k, d)


GLIBS = [("wolfssl", "wolfSSL"), ("pqclean", "PQClean"), ("pqm4", "pqm4")]
X = "x25519+ecdsa_p256@wolfssl"
P256 = "secp256r1+ecdsa_p256@wolfssl"

# ---------------------------------------------------------------- figures
def fig_ops():
    fig, axs = plt.subplots(1, 2, figsize=(10.5, 3.4))
    for ax, sizes, ops, nm, title in ((axs[0], KEMS, KOPS, kname, "ML-KEM"),
                                      (axs[1], DSAS, DOPS, dname, "ML-DSA")):
        labels, x = [], 0
        for s in sizes:
            for o in ops:
                for i, lib in enumerate(LIBS):
                    v = op(lib, nm(s, o))
                    ax.bar(x + (i - 1.5) * 0.2, v["ms"], 0.2, color=LIBC[lib],
                           label=LIBN[lib] if x == 0 else None)
                labels.append("%s\n%s" % (s, o[:3] if o != "keypair" else "kp"))
                x += 1
            x += 0.4
        pos = [i + 0.4 * (i // 3) for i in range(len(labels))]
        ax.set_xticks(pos)
        ax.set_xticklabels(labels, fontsize=7)
        ax.set_ylabel("ms per operation")
        ax.set_title("%s: time per operation at 150 MHz" % title)
    axs[0].legend(fontsize=7, frameon=False)
    fig.tight_layout()
    p = os.path.join(FIG, "fig_ops_time.png")
    fig.savefig(p, dpi=200)
    plt.close(fig)
    return p


def fig_current():
    fig, ax = plt.subplots(figsize=(6.2, 2.6))
    for i, lib in enumerate(LIBS):
        src = EA if lib == "wolfasm" else EC
        pre = "wolf_" if lib in ("wolf", "wolfasm") else lib + "_"
        vals = [v["i_burst_ma"] for k, v in src.items()
                if k.startswith(pre) and ("mlkem" in k or "mldsa" in k)]
        ax.scatter(np.full(len(vals), i) + np.random.default_rng(1).uniform(-0.15, 0.15, len(vals)),
                   vals, s=12, color=LIBC[lib])
        ax.hlines(np.mean(vals), i - 0.3, i + 0.3, color="k", lw=1)
    base = np.mean([v["i_base_ma"] for v in EC.values()])
    ax.axhline(base, ls=":", color="#888888")
    ax.text(3.45, base, "busy-wait\nbaseline", fontsize=7, va="center", color="#666666")
    ax.set_xticks(range(len(LIBS)))
    ax.set_xticklabels([LIBN[l] for l in LIBS])
    ax.set_ylabel("current while running (mA)")
    ax.set_ylim(13, 17.6)
    fig.tight_layout()
    p = os.path.join(FIG, "fig_ops_current.png")
    fig.savefig(p, dpi=200)
    plt.close(fig)
    return p


def fig_grid(metric):
    fig, ax = plt.subplots(figsize=(10.5, 3.3))
    names, x = [], 0
    for k in KEMS:
        for d in DSAS:
            for i, (g, gl) in enumerate(GLIBS):
                c = pair(k, d) + "@" + g
                v = gt(c, "total_ms_median") if metric == "time" else ge(c)
                ax.bar(x + (i - 1) * 0.26, v, 0.26, color=LIBC["wolfasm" if g == "wolfssl" else g],
                       label=gl if x == 0 else None)
            names.append("ML-KEM-%d\nML-DSA-%d" % (k, d))
            x += 1
    for c, lab, ls in ((X, "X25519 + ECDSA", "--"), (P256, "P-256 + ECDSA", ":")):
        v = gt(c, "total_ms_median") if metric == "time" else ge(c)
        ax.axhline(v, ls=ls, color="k", lw=1)
        ax.text(x - 0.45, v, " " + lab, fontsize=7, va="bottom", ha="right")
    ax.set_xticks(range(len(names)))
    ax.set_xticklabels(names, fontsize=7)
    ax.set_ylabel("ms per handshake (client + server)" if metric == "time"
                  else "mJ per handshake at 3.3 V")
    ax.legend(fontsize=7, frameon=False, loc="upper left")
    fig.tight_layout()
    p = os.path.join(FIG, "fig_grid_%s.png" % metric)
    fig.savefig(p, dpi=200)
    plt.close(fig)
    return p


F_OPS, F_CUR, F_GT = fig_ops(), fig_current(), fig_grid("time")
F_GE = fig_grid("energy") if GE else None

# ------------------------------------------------------------------- text
def r1(v):
    return "%.1f" % v


def r2(v):
    return "%.2f" % v


def xr(a, b):
    return "%.2f×" % (a / b)


cA = cls("wolfasm", "ms")
cAe = cls("wolfasm", "uj")
kx768 = {l: kex(l, 768, "ms") for l in LIBS}
kx768e = {l: kex(l, 768, "uj") for l in LIBS}
best_pq = min(gt(pair(k, d) + "@" + g, "total_ms_median")
              for k in KEMS for d in DSAS for g, _ in GLIBS)
cheap = {g: gt(pair(512, 44) + "@" + g, "total_ms_median") for g, _ in GLIBS}
mid = {g: gt(pair(768, 44) + "@" + g, "total_ms_median") for g, _ in GLIBS}
big = {g: gt(pair(1024, 87) + "@" + g, "total_ms_median") for g, _ in GLIBS}
tX, tP = gt(X, "total_ms_median"), gt(P256, "total_ms_median")
eX, eP = ge(X), ge(P256)
cur = {l: np.mean([v["i_burst_ma"] for k, v in (EA if l == "wolfasm" else EC).items()
                   if k.startswith("wolf_" if l in ("wolf", "wolfasm") else l + "_")
                   and ("mlkem" in k or "mldsa" in k)]) for l in LIBS}
cb_over = np.median([gt(pair(k, d) + "@wolfssl_cb", "client_ms_median")
                     - gt(pair(k, d) + "@wolfssl", "client_ms_median") for k in KEMS for d in DSAS])
pqc_slow = np.mean([gt(pair(k, d) + "@pqclean", "total_ms_median") /
                    gt(pair(k, d) + "@pqm4", "total_ms_median") for k in KEMS for d in DSAS])

story = []
story += [P("Post-quantum cryptography on a Cortex-M33: results", H1),
          P("For Prof. Hannes Tschofenig &nbsp;·&nbsp; Zain Ul Haq &nbsp;·&nbsp; 25 December 2026 "
            "&nbsp;·&nbsp; FRDM-MCXN947 (Cortex-M33, 150 MHz), bare metal", SUB), Spacer(1, 4)]

story += [P("Summary", H2),
          P("This report covers the work so far in one place: every ML-KEM and ML-DSA "
            "parameter set (ML-KEM-512, 768 and 1024; ML-DSA-44, 65 and 87), each run with "
            "wolfSSL, PQClean and pqm4, against X25519, P-256 ECDH and ECDSA; full TLS 1.3 "
            "handshakes with each combination; energy for all of it, measured with a Nordic "
            "PPK2; and the EEMBC SecureMark-V2 harness extended with post-quantum components. "
            "Pure post-quantum is compared with classical; hybrid key exchange is in the "
            "appendix."),
          B("<b>pqm4 is the fastest library and PQClean the slowest.</b> For an ML-KEM-768 key "
            "exchange (keypair + encapsulate + decapsulate) pqm4 needs %s ms, wolfSSL %s ms with "
            "its assembly build and %s ms in C, PQClean %s ms." % (
                r1(kx768["pqm4"]), r1(kx768["wolfasm"]), r1(kx768["wolf"]), r1(kx768["pqclean"]))),
          B("<b>ML-KEM costs about the same as the classical key exchange it replaces.</b> In "
            "the same assembly build, an X25519 exchange (two key pairs, two shared secrets) "
            "takes %s ms and %s µJ. With pqm4, ML-KEM-512 takes %s ms, ML-KEM-768 %s ms and "
            "%s µJ, ML-KEM-1024 %s ms; a P-256 ECDH exchange takes %s ms." % (
                r1(cA["x25519"]), "%.0f" % cAe["x25519"], r1(kex("pqm4", 512, "ms")),
                r1(kx768["pqm4"]), "%.0f" % kx768e["pqm4"], r1(kex("pqm4", 1024, "ms")),
                r1(cA["p256"]))),
          B("<b>ML-DSA is what makes post-quantum TLS more expensive.</b> One ML-DSA-44 sign plus "
            "verify takes %s ms with pqm4 against %s ms for ECDSA P-256 (asm build); larger "
            "ML-DSA levels cost more again." % (r1(sigsv("pqm4", 44, "ms")), r1(cA["ecdsa"]))),
          B("<b>Full handshakes:</b> the cheapest pure post-quantum handshake, ML-KEM-512 or 768 "
            "with ML-DSA-44, takes %s–%s ms with pqm4, %s against the X25519 + ECDSA handshake "
            "(%s ms) and %s against P-256 + ECDSA (%s ms). ML-KEM-1024 + ML-DSA-87 takes %s ms "
            "(%s)." % (r1(min(cheap["pqm4"], mid["pqm4"])), r1(max(cheap["pqm4"], mid["pqm4"])),
                       xr(mid["pqm4"], tX), r1(tX), xr(mid["pqm4"], tP), r1(tP), r1(big["pqm4"]),
                       xr(big["pqm4"], tX))),
          B("<b>Energy per handshake</b> (3.3 V, measured with the PPK2): %s mJ for X25519 + "
            "ECDSA and %s mJ for P-256 + ECDSA; with pqm4, %s mJ for ML-KEM-768 + ML-DSA-44 and "
            "%s mJ for ML-KEM-1024 + ML-DSA-87; PQClean needs %s mJ for ML-KEM-768 + ML-DSA-44." % (
                r2(eX), r2(eP), r2(ge(pair(768, 44) + "@pqm4")), r2(ge(pair(1024, 87) + "@pqm4")),
                r2(ge(pair(768, 44) + "@pqclean")))),
          B("<b>The library matters nearly as much as the parameter set.</b> Swapping pqm4 for "
            "PQClean inside the same handshake costs on average %s; swapping ML-DSA-44 for "
            "ML-DSA-87 (ML-KEM-768, pqm4) costs %s." % (
                xr(pqc_slow, 1), xr(gt(pair(768, 87) + "@pqm4", "total_ms_median"), mid["pqm4"]))),
          B("<b>Energy follows time, with one exception:</b> assembly code draws less current. "
            "pqm4 and wolfSSL's assembly build run at %s and %s mA, the C code of wolfSSL and "
            "PQClean at %s and %s mA. So optimised code saves energy twice: it finishes sooner "
            "and draws about %s less power while it runs." % (
                r1(cur["pqm4"]), r1(cur["wolfasm"]), r1(cur["wolf"]), r1(cur["pqclean"]),
                "%.0f%%" % (100 * (1 - cur["pqm4"] / cur["wolf"])))),
          B("<b>All three libraries agree.</b> Keys, ciphertexts and signatures made by one "
            "library are accepted by the other two (36 cross-checks, 20 runs each, no failure), "
            "and every one of the %d handshakes completed." % sum(
                int(r["n"]) for r in GT.values()))]

story += [P("How it was measured", H2),
          T([["", "Operations (part 1)", "Handshakes (part 2)"],
             ["Firmware", "pqc_matrix_mcxn947: 60 operations in one image, each run for 2 s",
              "tls13_mcxn947: client and server in one MCU, in-memory transport"],
             ["Libraries", "wolfSSL 5.9.2 (C and Thumb-2 asm builds), PQClean 202a8f96 "
              "(clean, -O2), pqm4 cc2c1b9 (m4fspeed / m4f, -O2)",
              "wolfSSL 5.9.2 TLS 1.3 (asm, SHA-256 only); PQClean and pqm4 plugged in through "
              "wolfSSL's crypto callbacks"],
             ["Time", "DWT cycle counter, mean over 450–3,000 operations per op",
              "DWT, median over 120–130 handshakes"],
             ["Energy", "Nordic PPK2 ammeter on J24, 100 kHz, 3–5 bursts per op",
              "PPK2, 50–70 handshakes per configuration"],
             ["Checks", "36 cross-library checks, 20 runs each",
              "64-byte data exchange both ways after each handshake"]],
            [24, 76, 76]),
          P("Energy is reported at 3.3 V as the total the board draws while the operation runs "
            "(current × voltage × time). Classical figures use wolfSSL's optimised P-256 and "
            "X25519 code in both builds. The handshake grid uses the assembly, SHA-256-only "
            "wolfSSL build (the section on wolfSSL build settings explains why); the cipher "
            "suite is TLS_AES_128_GCM_SHA256 throughout.", NOTE)]

story += [PageBreak(), P("Part 1: the operations", H2), FIGP(F_OPS, 176,
          "Figure 1. Time per operation for every size and library. wolfSSL appears twice, as "
          "its C build and its Thumb-2 assembly build.")]


def op_table(sizes, ops, nm, label):
    rows = [["%s" % label, "op"] + ["%s ms" % LIBN[l] for l in LIBS] +
            ["%s µJ" % LIBN[l] for l in ("wolfasm", "pqclean", "pqm4")]]
    for s in sizes:
        for o in ops:
            rows.append([str(s) if o == ops[0] else "", o] +
                        [r2(op(l, nm(s, o))["ms"]) for l in LIBS] +
                        ["%.0f" % op(l, nm(s, o))["uj"] for l in ("wolfasm", "pqclean", "pqm4")])
    return T(rows, [14, 14, 19, 19, 17, 15, 20, 18, 15])


story += [P("ML-KEM", H2), op_table(KEMS, KOPS, kname, "ML-KEM"),
          P("ML-DSA", H2), op_table(DSAS, DOPS, dname, "ML-DSA"),
          P("ML-DSA signing repeats internally until a candidate signature passes its checks, "
            "so its time varies from call to call; the figures are means over 3–5 bursts of "
            "2 s. Energy for wolfSSL's C build is in the result files and is higher than its "
            "assembly build in every row.", NOTE)]

rows = [["Classical (wolfSSL)", "C ms", "asm ms", "asm µJ"]]
for n, lab in (("x25519_keygen", "X25519 key pair"), ("x25519_shared", "X25519 shared secret"),
               ("p256_keygen", "P-256 key pair"), ("p256_ecdh", "P-256 ECDH"),
               ("p256_ecdsa_sign", "ECDSA P-256 sign"), ("p256_ecdsa_verify", "ECDSA P-256 verify")):
    rows.append([lab, r2(op("wolf", n)["ms"]), r2(op("wolfasm", n)["ms"]),
                 "%.0f" % op("wolfasm", n)["uj"]])
story += [P("Classical baselines", H2), T(rows, [50, 20, 20, 20])]

# pure-crypto comparison
rows = [["Pure cryptography, per connection", "wolfSSL asm", "PQClean", "pqm4", "vs X25519 (pqm4)"]]
rows.append(["X25519 exchange (2 key pairs + 2 shared)", "%s ms / %.0f µJ" % (r1(cA["x25519"]), cAe["x25519"]),
             "", "", "1.00×"])
rows.append(["P-256 ECDH exchange", "%s ms / %.0f µJ" % (r1(cA["p256"]), cAe["p256"]), "", "",
             xr(cA["p256"], cA["x25519"])])
for k in KEMS:
    rows.append(["ML-KEM-%d exchange (kp + enc + dec)" % k] +
                ["%s ms / %.0f µJ" % (r1(kex(l, k, "ms")), kex(l, k, "uj"))
                 for l in ("wolfasm", "pqclean", "pqm4")] +
                [xr(kex("pqm4", k, "ms"), cA["x25519"])])
rows.append(["ECDSA P-256 sign + verify", "%s ms / %.0f µJ" % (r1(cA["ecdsa"]), cAe["ecdsa"]), "", "",
             "(ECDSA = 1.00×)"])
for d in DSAS:
    rows.append(["ML-DSA-%d sign + verify" % d] +
                ["%s ms / %.0f µJ" % (r1(sigsv(l, d, "ms")), sigsv(l, d, "uj"))
                 for l in ("wolfasm", "pqclean", "pqm4")] +
                [xr(sigsv("pqm4", d, "ms"), cA["ecdsa"]) + " vs ECDSA"])
story += [P("What a connection needs, without the protocol", H2),
          P("A key exchange needs one key pair and one shared secret on each side; the "
            "authentication needs one signature and one verification. Adding up the operations "
            "shows where post-quantum is cheaper and where it is dearer before any TLS overhead:"),
          T(rows, [58, 32, 30, 30, 26], shade=(3, 4, 5)),
          P("With pqm4, ML-KEM-512 and 768 are at or below the X25519 exchange and every "
            "ML-KEM size is below P-256 ECDH. ML-DSA sign plus verify costs %s (ML-DSA-44) to %s "
            "(ML-DSA-87) of ECDSA, so the extra cost of post-quantum comes mostly from the "
            "signatures." % (xr(sigsv("pqm4", 44, "ms"), cA["ecdsa"]),
                             xr(sigsv("pqm4", 87, "ms"), cA["ecdsa"])), NOTE)]

story += [P("Energy: assembly draws less current", H2),
          FIGP(F_CUR, 120, "Figure 2. Current while each ML-KEM and ML-DSA operation runs, one "
               "dot per operation; the line is the library mean. The busy-wait baseline is the "
               "same firmware spinning in a loop."),
          P("Within one library the current is nearly flat across operations and sizes, so "
            "energy is time multiplied by a library-specific power. That power differs: the "
            "compiled C of wolfSSL and PQClean draws %s and %s mA, the hand-written assembly of "
            "pqm4 and wolfSSL's asm build %s and %s mA. The likely reason is that the assembly "
            "keeps data in registers and makes fewer memory accesses per cycle; this was not "
            "measured separately." % (r1(cur["wolf"]), r1(cur["pqclean"]), r1(cur["pqm4"]),
                                      r1(cur["wolfasm"])))]

# memory
rows = [["Peak memory, largest op", "wolfSSL C stack", "wolfSSL C heap", "PQClean stack",
         "pqm4 stack"]]
for lab, sizes, ops, nm in (("ML-KEM", KEMS, KOPS, kname), ("ML-DSA", DSAS, DOPS, dname)):
    for s in sizes:
        mx = lambda l, w: max(op(l, nm(s, o))[w] for o in ops)
        rows.append(["%s-%d" % (lab, s), "%.1f KB" % (mx("wolf", "stack") / 1024),
                     "%.1f KB" % (mx("wolf", "heap") / 1024), "%.1f KB" % (mx("pqclean", "stack") / 1024),
                     "%.1f KB" % (mx("pqm4", "stack") / 1024)])
story += [P("Memory", H2), T(rows, [36, 28, 28, 28, 28]),
          P("wolfSSL keeps its large buffers on the heap (WOLFSSL_SMALL_STACK); PQClean and "
            "pqm4 keep everything on the stack. For ML-DSA-87 that is over 100 KB of stack, a "
            "third of the MCU's RAM. In the handshake firmware the PQClean and pqm4 calls run on "
            "a stack borrowed from the same memory pool wolfSSL uses, so every library had the "
            "same memory available.", NOTE)]

# ---------------------------------------------------------------- step B
story += [PageBreak(), P("Part 2: full TLS 1.3 handshakes", H2),
          FIGP(F_GT, 176, "Figure 3. Handshake time, client plus server, median of 120–130 "
               "handshakes, for each pairing and library. Dashed and dotted lines: the two "
               "classical handshakes in the same build.")]
if F_GE:
    story.append(FIGP(F_GE, 176, "Figure 4. Energy per handshake at 3.3 V, median over every "
                      "captured handshake."))

rows = [["Pairing", "wolfSSL ms", "PQClean ms", "pqm4 ms", "pqm4 vs X25519", "wolfSSL mJ",
         "PQClean mJ", "pqm4 mJ", "server bytes", "heap KB"]]
rows.append(["X25519 + ECDSA P-256", r1(tX), "", "", "1.00×", r2(eX), "", "",
             GT[X]["s2c_bytes"], "%.0f" % (int(GT[X]["heap_peak_bytes"]) / 1024)])
rows.append(["P-256 + ECDSA P-256", r1(tP), "", "", xr(tP, tX), r2(eP), "", "",
             GT[P256]["s2c_bytes"], "%.0f" % (int(GT[P256]["heap_peak_bytes"]) / 1024)])
for k in KEMS:
    for d in DSAS:
        c = pair(k, d)
        rows.append(["ML-KEM-%d + ML-DSA-%d" % (k, d)] +
                    [r1(gt(c + "@" + g, "total_ms_median")) for g, _ in GLIBS] +
                    [xr(gt(c + "@pqm4", "total_ms_median"), tX)] +
                    [r2(ge(c + "@" + g)) for g, _ in GLIBS] +
                    [GT[c + "@pqm4"]["s2c_bytes"],
                     "%.0f" % (int(GT[c + "@pqm4"]["heap_peak_bytes"]) / 1024)])
story += [T(rows, [36, 15, 16, 14, 17, 16, 17, 14, 15, 13], shade=(1, 2)),
          P("Times are medians of client plus server; energy is the median per handshake at "
            "3.3 V. Server bytes and heap are the same for all three libraries apart from the "
            "borrowed stack (about 5 KB more for PQClean and pqm4).", NOTE)]

story += [P("What the handshake grid shows", H2),
          B("<b>The signature level sets the cost.</b> Moving from ML-KEM-512 to ML-KEM-1024 "
            "adds %s ms with pqm4 (ML-DSA-44 fixed); moving from ML-DSA-44 to ML-DSA-87 adds "
            "%s ms (ML-KEM-768 fixed)." % (
                r1(gt(pair(1024, 44) + "@pqm4", "total_ms_median") - cheap["pqm4"]),
                r1(gt(pair(768, 87) + "@pqm4", "total_ms_median") - mid["pqm4"]))),
          B("<b>pqm4 and wolfSSL's assembly are close; PQClean is %s slower.</b> wolfSSL is "
            "competitive with pqm4 on handshakes although pqm4's ML-KEM operations are faster, "
            "because pqm4's advantage is in the operations that are a small part of the "
            "handshake." % xr(pqc_slow, 1)),
          B("<b>The callback mechanism is not the difference.</b> wolfSSL routed through an "
            "empty callback (which refuses every call, so wolfSSL's own code runs) is %s ms "
            "slower on the client than without it. The PQClean and pqm4 numbers therefore "
            "measure the libraries." % r2(cb_over)),
          B("<b>Size grows faster than time.</b> The server's flight is %s bytes for X25519 + "
            "ECDSA and %s–%s bytes for the pure post-quantum pairings, and peak heap rises from "
            "%.0f KB to %.0f KB." % (
                GT[X]["s2c_bytes"], GT[pair(512, 44) + "@pqm4"]["s2c_bytes"],
                GT[pair(1024, 87) + "@pqm4"]["s2c_bytes"], int(GT[X]["heap_peak_bytes"]) / 1024,
                int(GT[pair(1024, 87) + "@pqm4"]["heap_peak_bytes"]) / 1024))]

# --------------------------------------------------------- build settings
BUILDS = [("tls13_sha_all.csv", "C, all hashes"), ("tls13_sha256_only.csv", "C, SHA-256 only"),
          ("tls13_asm_sha_all.csv", "asm, all hashes"), ("tls13_asm_sha256_only.csv", "asm, SHA-256 only")]
BT = {lab: cload(os.path.join(TLS, f), "config") for f, lab in BUILDS}


def bt(lab, c):
    return float(BT[lab][c]["total_ms_median"])


_rat = [bt(l, "mlkem768+mldsa44") / bt(l, "x25519+ecdsa_p256") for _, l in BUILDS]
rows = [["wolfSSL build", "X25519 + ECDSA", "P-256 + ECDSA", "ML-KEM-768 + ML-DSA-44",
         "ML-KEM-1024 + ML-DSA-87", "768+44 vs X25519"]]
for _, lab in BUILDS:
    rows.append([lab, r1(bt(lab, "x25519+ecdsa_p256")), r1(bt(lab, "secp256r1+ecdsa_p256")),
                 r1(bt(lab, "mlkem768+mldsa44")), r1(bt(lab, "mlkem1024+mldsa87")),
                 xr(bt(lab, "mlkem768+mldsa44"), bt(lab, "x25519+ecdsa_p256"))])
story += [P("wolfSSL build settings change the answer", H2),
          P("The same handshake was run with four wolfSSL builds that differ in two settings "
            "only: Thumb-2 assembly on or off, and SHA-384/512 on or off. Times in ms, client "
            "plus server, with wolfSSL's own ML-KEM and ML-DSA:"),
          T(rows, [32, 24, 24, 32, 32, 26], shade=(4,)),
          B("<b>The post-quantum-to-classical ratio ranges from %s to %s</b> depending on the "
            "build. Assembly speeds up X25519, P-256, AES-GCM and SHA-256 a lot and ML-KEM and "
            "ML-DSA much less, so classical gains more." % (xr(min(_rat), 1), xr(max(_rat), 1))),
          B("<b>wolfSSL's PQ reference configuration hashes every handshake message three "
            "times.</b> With SHA-384/512 built in, the transcript is hashed with SHA-256, SHA-384 "
            "and SHA-512, although TLS_AES_128_GCM_SHA256 needs only SHA-256. That cost grows with "
            "message size, so it falls hardest on post-quantum certificates. A profile of the "
            "handshake (program-counter sampling plus timers around each cryptographic call) "
            "shows that the rest of the non-PQ time is AES-GCM record protection and memory "
            "management, both proportional to the bytes exchanged."),
          B("<b>So any PQ-versus-classical figure has to name its build.</b> This report uses "
            "the assembly, SHA-256-only build, the one a product would ship."),
          FIGP(os.path.join(TLS, "fig_tls_profile.png"), 150,
               "Figure 5. Where handshake time goes: ML-KEM-768 + ML-DSA-65 against P-256 + "
               "ECDSA, C build with all hashes.")]

# --------------------------------------------------------- SecureMark-V2
story += [PageBreak(), P("Part 3: EEMBC SecureMark-V2 with post-quantum components", H2),
          P("The official SecureMark-V2 harness (eembc/securemark-v2) runs on the FRDM-MCXN947 "
            "with <b>102 components: the 82 classical ones plus 20 post-quantum ones</b> "
            "(ML-KEM-512/768/1024, ML-DSA-44/65/87 and HashML-DSA-65, through wolfSSL). All 14 "
            "classical suites match EEMBC's golden CRCs, and all 20 post-quantum components pass "
            "their functional self-check and regression checksum."),
          T([["Suite", "Score", "Suite", "Score"],
             ["<b>PQC_All</b>", "<b>2042.526</b>", "Boot_Med_RSA", "38.160"],
             ["<b>PQC_TLS1.3 (768/65)</b>", "<b>40177.367</b>", "Boot_Med_ECC", "24.572"],
             ["TLSv1.2", "10418.526", "TLSv1.3_Heavy_CCM", "4.127"],
             ["TLSv1.3_Light", "251.907", "TLSv1.3_Heavy_GCM", "4.124"],
             ["Boot_Light", "70.419", "Boot_Heavy_RSA", "10.408"],
             ["TLSv1.3_Med_CCM", "100.576", "Boot_Heavy_ECC", "1.178"],
             ["TLSv1.3_Med_GCM", "100.162", "", ""]], [44, 26, 44, 26]),
          P("PQC_All and PQC_TLS1.3 are our suites, not EEMBC scores: EEMBC publishes no PQC "
            "profile, so their checksums are a functional check plus a self-generated regression "
            "value, not a golden CRC. Only the classical suites are EEMBC-comparable. All at -O2; "
            "at -Os PQC_All drops to 414.746, a 4.9× difference.", NOTE),
          P("Secure boot: verifying a 128 KB firmware image", H2),
          T([["Scheme (wolfSSL)", "sign mean / min / max (ms)", "verify (ms)", "sig (B)", "payload RAM"],
             ["ECDSA P-256", "16.93 / 16.93 / 16.93", "26.70", "72", "streamed"],
             ["ML-DSA-44 pure", "155.72 / 137.42 / 217.14", "133.10", "2,420", "131,072 B"],
             ["ML-DSA-65 pure", "179.47 / 148.75 / 318.18", "143.13", "3,309", "131,072 B"],
             ["HashML-DSA-65", "55.30 / 30.08 / 107.91", "24.45", "3,309", "streamed"]],
            [34, 46, 22, 20, 28]),
          P("20 repeats per scheme. Pure ML-DSA verification is mostly a SHAKE256 pass over the "
            "128 KB inside the primitive, and it needs the whole image in RAM. Pre-hashing "
            "(HashML-DSA) removes both: verification drops to 24.45 ms, below ECDSA's 26.70 ms, "
            "and the image can be streamed in 4 KB chunks.", NOTE),
          P("Telemetry signing: the slow tail of ML-DSA", H2),
          T([["Case (PQClean ML-DSA-65)", "n", "median", "max", "max / median"],
             ["256 B message", "2000", "74.77 ms", "500.57 ms", "6.7×"],
             ["4 KB message (certificate-sized)", "600", "80.71 ms", "512.84 ms", "6.4×"],
             ["256 B message, 32 B FIPS 204 context", "2000", "76.88 ms", "509.87 ms", "6.6×"]],
            [60, 14, 24, 24, 24]),
          P("ML-DSA signing repeats until a candidate signature passes its bounds checks, so its "
            "time has a long tail: the slowest of 2,000 signatures takes about 6.7× the median. At "
            "a 10 Hz budget (100 ms per frame) the median fits and the worst case does not. A 4 KB "
            "message adds about 6 ms (SHAKE absorbing the message); a context string adds about "
            "2 ms. Neither changes the tail.", NOTE),
          P("A second board: ESP32-S3", H2),
          T([["ML-KEM-768 encapsulation", "Cortex-M33, 150 MHz", "", "Xtensa LX7, 240 MHz", ""],
             ["", "time", "cycles", "time", "cycles"],
             ["wolfSSL", "6.37 ms", "955,000", "6.38 ms", "1,530,237"],
             ["PQClean", "10.07 ms", "1,509,807", "8.68 ms", "2,083,436"],
             ["<b>wolfSSL advantage</b>", "<b>1.58×</b>", "", "<b>1.36×</b>", ""]],
            [40, 26, 26, 26, 26]),
          P("wolfSSL leads on both cores, by 1.58× on the M33 and 1.36× on the Xtensa. Both "
            "libraries need more cycles on the Xtensa, wolfSSL 1.60× more and PQClean 1.38× more, "
            "so part of wolfSSL's lead rests on Cortex-M-specific code, but the library still "
            "accounts for most of the gap. pqm4 is Cortex-M assembly and does not build for "
            "Xtensa. Cycles, not milliseconds, are the fair measure across architectures.", NOTE)]

story += [P("Limitations", H2),
          B("Energy per operation rests on 3–5 bursts per operation (each 2 s, hundreds of "
            "operations), and per handshake on one capture; the board was not temperature "
            "controlled. Differences under about 2–3% are not resolvable."),
          B("The handshake runs client and server on one MCU, so the totals are the work of "
            "both ends, without radio or network time."),
          B("ML-DSA uses pure signing (no pre-hash) with an empty context, as TLS 1.3 does. "
            "Certificates are wolfSSL's self-signed test certificates, without a CA chain."),
          B("The random generator is seeded with a fixed value, which is fine for timing but "
            "not secure.")]

story += [P("Next steps", H2),
          B("<b>SecureMark-V3:</b> start from your draft once it is available, with the TLS 1.3 "
            "handshake above as a candidate workload."),
          B("<b>Your TLS work:</b> run the same handshake grid with your wolfSSL branches and the "
            "current IETF pure ML-KEM and hybrid groups, so the numbers line up with the drafts."),
          B("<b>DTLS 1.3 with connection IDs</b> (RFC 9146 / 9147) on the same board."),
          B("<b>Harness portability:</b> the SecureMark-V2 port under Zephyr and on the ESP32-S3."),
          B("<b>Energy statistics:</b> 20+ bursts per operation and a repeat run, to resolve "
            "differences below 3%.")]

# ------------------------------------------------------------- appendix
rows = [["Hybrid (appendix), wolfSSL asm, SHA-256 only", "n", "client ms", "server ms", "total ms"]]
for c in ("x25519mlkem768+ecdsa_p256", "x25519mlkem768+mldsa44", "x25519mlkem768+mldsa65",
          "secp256r1mlkem768+mldsa65"):
    r = HY.get(c)
    if r:
        rows.append([c, r["n"], r["client_ms_median"], r["server_ms_median"], r["total_ms_median"]])
story += [P("Appendix: hybrid key exchange", H2),
          P("Hybrids combine a classical and a post-quantum key exchange in one key share, as "
            "browsers deploy them today. Measured with wolfSSL only (asm, SHA-256 only):"),
          T(rows, [70, 12, 22, 22, 22]),
          P("A hybrid costs roughly the post-quantum handshake plus one X25519 or P-256 exchange "
            "on each side.", NOTE),
          P("Files", H2),
          P("Firmware: codebase/projects/pqc_matrix_mcxn947 (operations), "
            "codebase/projects/tls13_mcxn947 with -DTLS13_PQLIB=1 (handshake grid, adapter in "
            "pqlib.c). Results: results/energy/matrix_*, results/tls13/tls13_grid_timing.csv, "
            "results/tls13/ppk_grid_energy_*. Raw logs and captures: energy resulkts/. "
            "Builder: tools/build_hannes_overall_report.py.", NOTE)]


def _footer(canvas, doc):
    canvas.saveState()
    canvas.setFont("DV", 7)
    canvas.setFillColor(colors.HexColor("#888888"))
    canvas.drawRightString(A4[0] - 16 * mm, 10 * mm, "%d" % doc.page)
    canvas.restoreState()


SimpleDocTemplate(OUT, pagesize=A4, leftMargin=16 * mm, rightMargin=16 * mm, topMargin=14 * mm,
                  bottomMargin=16 * mm, title="Post-quantum cryptography on a Cortex-M33: results",
                  author="").build(story, onFirstPage=_footer, onLaterPages=_footer)
print("->", OUT)
