#!/usr/bin/env python3
"""Log a serial port with a host timestamp on every line; survives USB replugs.

Each output line is  <unix time of arrival>\t<line as received>
so it can be aligned with a PPK2 capture (ppk2_capture.py --npz stores the
host time of its first sample).

Usage:  python serial_log.py COM9 300 out.txt [baud]
"""
import sys
import time

import serial


def main():
    port, secs, out_path = sys.argv[1], float(sys.argv[2]), sys.argv[3]
    baud = int(sys.argv[4]) if len(sys.argv) > 4 else 115200
    end = time.time() + secs
    p, buf = None, b""
    with open(out_path, "w", encoding="utf-8") as out:
        while time.time() < end:
            if p is None:
                try:
                    p = serial.Serial(port, baud, timeout=0.2)
                    out.write("%.3f\t[open]\n" % time.time()); out.flush()
                except Exception:
                    time.sleep(0.3)
                    continue
            try:
                d = p.read(512)
            except Exception:
                try:
                    p.close()
                except Exception:
                    pass
                p = None
                out.write("%.3f\t[lost]\n" % time.time()); out.flush()
                continue
            if not d:
                continue
            buf += d.replace(b"\x00", b"")
            while b"\n" in buf:
                line, buf = buf.split(b"\n", 1)
                text = line.decode(errors="replace").rstrip("\r")
                if text:
                    out.write("%.3f\t%s\n" % (time.time(), text)); out.flush()


if __name__ == "__main__":
    main()
