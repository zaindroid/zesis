#!/usr/bin/env python3
"""Capture ML-KEM-768 energy from the PPK2 and compute energy per operation.

Firmware: pqc_energy_mcxn947, which runs marked bursts of keypair+encapsulate
(GPIO P0_29 high during each burst, ~1.5 s idle between them).

Wiring for Ampere Meter mode:
    supply 3.3 V -> PPK2 VIN
    PPK2 VOUT    -> J24 pin 1 (P3V3_MCU)
    GND          -> board GND
    J24 jumper   REMOVED
    PPK2 in SOURCE mode supplies the MCU rail; serial disconnected

Usage:
    python capture_energy.py <port> <label> [seconds]
"""
import sys
import time

from ppk2_api.ppk2_api import PPK2_API

VOLTAGE_MV = 3300
BURST_OPS = 200


def capture(port, seconds):
    p = PPK2_API(port, timeout=1)
    p.set_source_voltage(VOLTAGE_MV)
    p.use_source_meter()
    p.toggle_DUT_power("ON")
    p.start_measuring()
    raw = b""
    t0 = time.time()
    while time.time() - t0 < seconds:
        raw += p.get_data()
        time.sleep(0.05)
    p.stop_measuring()
    samples, _digital = p.get_samples(raw)
    return samples


def main():
    port = sys.argv[1] if len(sys.argv) > 1 else "COM4"
    label = sys.argv[2] if len(sys.argv) > 2 else "run"
    seconds = float(sys.argv[3]) if len(sys.argv) > 3 else 8.0

    samples = capture(port, seconds)
    if not samples:
        print("no samples captured")
        return 1

    # PPK2 samples at ~10 kHz in ampere-meter mode: 100 us per sample.
    dt = 1e-4
    cur = [int(c) for c in samples]

    # Burst detection: current above a threshold set between the idle floor and
    # the active level. The median is the idle floor when bursts are short.
    ordered = sorted(cur)
    median = ordered[len(ordered) // 2]
    peak = ordered[int(len(ordered) * 0.95)]
    thresh = median + (peak - median) // 2

    bursts, run = [], None
    for i, c in enumerate(cur):
        if c > thresh and run is None:
            run = i
        elif c <= thresh and run is not None:
            if i - run > 100:          # ignore blips under 10 ms
                bursts.append((run, i))
            run = None
    if run is not None:
        bursts.append((run, len(cur)))

    v = VOLTAGE_MV / 1000.0
    out = []
    for a, b in bursts:
        mj = sum(cur[a:b]) * 1e-6 * v * dt * 1000.0
        ms = (b - a) * dt * 1000.0
        out.append((ms, mj, mj / BURST_OPS * 1000.0))   # burst ms, mJ, uJ per op

    print("%-10s samples=%d  idle=%d uA  peak=%d uA  bursts=%d"
          % (label, len(cur), median, peak, len(bursts)))
    for ms, mj, uj in out:
        print("  burst %.1f ms  %.3f mJ  %.1f uJ/op" % (ms, mj, uj))

    if out:
        avg_uj = sum(o[2] for o in out) / len(out)
        print("  mean %.1f uJ per keypair+encapsulate" % avg_uj)

    with open("results/energy_%s.csv" % label, "w") as f:
        f.write("index,current_uA\n")
        for i, c in enumerate(cur):
            f.write("%d,%d\n" % (i, c))
    print("  raw -> results/energy_%s.csv" % label)
    return 0


if __name__ == "__main__":
    sys.exit(main())
