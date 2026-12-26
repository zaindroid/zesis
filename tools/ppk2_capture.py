#!/usr/bin/env python3
"""Record a PPK2 capture from the command line, with a live summary.

Ammeter mode by default (PPK2 in series across J24, board powered from USB).
Samples current and the 8 logic inputs at 100 kHz, prints one line every
0.5 s (mean / max current, D0 state, bursts seen so far) and writes the same
CSV the nRF Power Profiler app exports:  Timestamp(ms),Current(uA),D0-D7
(D0 is the first character of the digital column).

The nRF Power Profiler app must be disconnected from the PPK2 first: only one
program can hold its serial port.

Usage
  python ppk2_capture.py --label wolfssl_mlkem768 --seconds 40
      [--port COM4] [--mode ampere|source] [--mv 3300] [--out "energy resulkts"]
"""
import argparse
import os
import sys
import time

import numpy as np
from ppk2_api.ppk2_api import PPK2_API

FS = 100_000          # PPK2 sample rate


def find_port():
    for dev in PPK2_API.list_devices():
        return dev[0] if isinstance(dev, (list, tuple)) else dev
    return None


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--label", required=True)
    ap.add_argument("--seconds", type=float, default=30.0)
    ap.add_argument("--port")
    ap.add_argument("--mode", choices=["ampere", "source"], default="ampere")
    ap.add_argument("--mv", type=int, default=3300,
                    help="supply voltage (source mode) or DUT voltage (ampere mode)")
    ap.add_argument("--out", default="energy resulkts")
    ap.add_argument("--npz", action="store_true",
                    help="save compressed numpy (current uA float32, digital uint8, t0) instead of CSV")
    ap.add_argument("--save-last", type=float, default=0.0,
                    help="write only the last N seconds to the CSV (0 = everything)")
    ap.add_argument("--keep-power", action="store_true",
                    help="send no mode/voltage/power commands: measure the path as it is, so the MCU rail is never interrupted")
    ap.add_argument("--arm-only", action="store_true",
                    help="set the mode and switch the DUT path on, then exit without measuring")
    ap.add_argument("--cycle-power", type=float, default=0.0,
                    help="switch the DUT output off for this many seconds first, for a clean power-on reset")
    a = ap.parse_args()

    port = a.port or find_port() or "COM4"
    ppk = PPK2_API(port, timeout=1, write_timeout=1, exclusive=True)
    ppk.get_modifiers()                      # loads the device calibration
    if a.keep_power:
        # Only tell the library what the device is already set to, so the
        # sample conversion is right; nothing is sent that could glitch the rail.
        from ppk2_api.ppk2_api import PPK2_Modes
        ppk.mode = PPK2_Modes.AMPERE_MODE if a.mode == "ampere" else PPK2_Modes.SOURCE_MODE
        ppk.current_vdd = a.mv
    else:
        ppk.set_source_voltage(a.mv)
        if a.mode == "ampere":
            ppk.use_ampere_meter()
        else:
            ppk.use_source_meter()
        if a.cycle_power > 0:
            ppk.toggle_DUT_power("OFF")
            print("DUT power off for %.1f s" % a.cycle_power, flush=True)
            time.sleep(a.cycle_power)
        # The DUT switch closes the series path in ampere mode too; without it the
        # MCU side of J24 is unpowered.
        ppk.toggle_DUT_power("ON")
        time.sleep(1.0)
    if a.arm_only:
        print("PPK2 armed: %s mode, DUT path ON. Not measuring." % a.mode)
        return 0

    cur_chunks, dig_chunks = [], []
    print("recording %.0f s on %s, %s mode, %d mV" % (a.seconds, port, a.mode, a.mv), flush=True)
    ppk.start_measuring()
    t0 = time.time()
    t0_epoch = t0           # host time of the first sample, for aligning other logs
    next_report = 0.5
    seen_low_high = 0
    last_d0 = None
    try:
        while time.time() - t0 < a.seconds:
            raw = ppk.get_data()
            if raw:
                samples, digital = ppk.get_samples(raw)
                if samples:
                    c = np.asarray(samples, dtype=np.float32)
                    d = np.asarray(digital, dtype=np.uint8)
                    cur_chunks.append(c)
                    dig_chunks.append(d)
                    d0 = d & 1
                    if last_d0 is not None:
                        seen_low_high += int(np.count_nonzero(np.diff(np.r_[last_d0, d0]) == 1))
                    else:
                        seen_low_high += int(np.count_nonzero(np.diff(d0) == 1))
                    last_d0 = d0[-1]
            el = time.time() - t0
            if el >= next_report and cur_chunks:
                n = int(0.5 * FS)
                recent = np.concatenate(cur_chunks[-40:])[-n:]
                rd = np.concatenate(dig_chunks[-40:])[-n:]
                print("t=%5.1fs  mean=%7.3f mA  max=%7.3f mA  D0=%s  bursts_started=%d"
                      % (el, recent.mean() / 1000, recent.max() / 1000,
                         "HIGH" if rd[-1] & 1 else "low ", seen_low_high), flush=True)
                next_report += 0.5
            time.sleep(0.01)
    finally:
        ppk.stop_measuring()
        if a.mode == "source":
            ppk.toggle_DUT_power("OFF")

    if not cur_chunks:
        print("no samples received")
        return 1
    cur = np.concatenate(cur_chunks)
    dig = np.concatenate(dig_chunks)
    recorded_s = len(cur) / FS
    if a.save_last > 0 and len(cur) > a.save_last * FS:
        keep = int(a.save_last * FS)
        print("keeping the last %.0f s of %.1f s recorded" % (a.save_last, len(cur) / FS))
        cur, dig = cur[-keep:], dig[-keep:]
    t_ms = np.arange(len(cur)) * (1000.0 / FS)

    os.makedirs(a.out, exist_ok=True)
    stamp = time.strftime("%Y%m%dT%H%M%S")
    if a.npz:
        # host epoch of the first *saved* sample
        t_first = t0_epoch + (recorded_s - len(cur) / FS)
        path = os.path.join(a.out, "ppk_%s_%s.npz" % (a.label, stamp))
        np.savez_compressed(path, current_ua=cur.astype(np.float32), digital=dig,
                            fs=FS, t0_epoch=t_first, mode=a.mode, mv=a.mv)
        print("samples=%d saved (%.1f s); recorded %.1f s of %.1f s requested  mean=%.3f mA"
              % (len(cur), len(cur) / FS, recorded_s, a.seconds, cur.mean() / 1000))
        if recorded_s < 0.9 * a.seconds:
            print("WARNING: fewer samples than expected; USB reads fell behind")
        print("-> " + path)
        return 0
    path = os.path.join(a.out, "ppk_%s_%s.csv" % (a.label, stamp))
    # D0-D7 as one string, D0 first, as the app writes it.
    bits = np.unpackbits(dig[:, None], axis=1, bitorder="little")
    dstr = np.array(["".join(map(str, r)) for r in bits]) if len(dig) < 200_000 else None
    with open(path, "w", newline="") as fh:
        fh.write("Timestamp(ms),Current(uA),D0-D7\n")
        if dstr is None:
            # fast path for long captures: build the digital strings per unique byte
            lut = {v: "".join(str((v >> k) & 1) for k in range(8)) for v in np.unique(dig)}
            for t, c, d in zip(t_ms, cur, dig):
                fh.write("%.2f,%.3f,%s\n" % (t, c, lut[int(d)]))
        else:
            for t, c, d in zip(t_ms, cur, dstr):
                fh.write("%.2f,%.3f,%s\n" % (t, c, d))

    secs = len(cur) / FS
    print("samples=%d saved (%.1f s); recorded %.1f s of %.1f s requested  mean=%.3f mA"
          % (len(cur), secs, recorded_s, a.seconds, cur.mean() / 1000))
    if recorded_s < 0.9 * a.seconds:
        print("WARNING: fewer samples than expected; USB reads fell behind")
    print("-> " + path)
    return 0


if __name__ == "__main__":
    sys.exit(main())
