# tools

Capture, analysis and report scripts. Run them from the repository root with
Python 3.13 (`pip install pyserial numpy scipy matplotlib reportlab pymupdf ppk2-api`).

## Capture

| Script | Use |
|---|---|
| `serial_log.py` | `python tools/serial_log.py COM9 <seconds> <out.txt> [baud]`: logs the board's serial port, one host timestamp per line (`<unix time>\t<line>`); survives USB replugs |
| `ppk2_capture.py` | `python tools/ppk2_capture.py --label <name> --seconds <s> --npz --port COM4`: records the PPK2 at 100 kHz into `energy resulkts/ppk_<label>_<timestamp>.npz` (current in µA plus the host time of the first sample) with a live summary |

### PPK2 set-up (FRDM-MCXN947)

1. Close the nRF Power Profiler app (only one program can own the PPK2 port).
2. Remove the **J24** jumper. PPK2 **VIN** to the J24 pad marked MCU (3.3 V supply side),
   **VOUT** to the other pad, **GND** to board ground. The board stays powered from its USB.
3. Start `ppk2_capture.py` (ammeter mode, it switches the PPK2 path on and holds it).
4. If the reading sits at about 4.2 mA the MCU has not started cleanly: unplug only
   the board's USB for about 5 s and plug it back in while the capture runs.
5. Flash or reset the firmware; blocks appear at 13-17 mA with 12 MHz gaps at about 2.5 mA.
6. Put the J24 jumper back for runs without the PPK2.

Voltage is taken as 3.3 V in all energy figures.

## Analysis

| Script | Input | Output |
|---|---|---|
| `ppk_energy.py` | PPK2 CSV of a burst firmware (`pqc_energy_mcxn947/main.c`) | `results/energy/<label>.json`, spectrum `_psd.npz`, figure |
| `ppk_suite.py` | `.npz` capture + serial log of `suite.c` (energy suite or operation matrix) | `results/energy/<label>_summary.json`, `_bursts.csv`, figure |
| `matrix_summary.py` | serial log of `pqc_matrix_mcxn947` | `results/energy/matrix_ops_<build>.csv` (time, spread, stack, heap) |
| `tls13_summary.py` | serial log of `tls13_mcxn947` | handshake table (`results/tls13/tls13_*.csv`) |
| `ppk_tls13.py` | `.npz` capture + serial log of a `TLS13_ENERGY=1` image | `results/tls13/ppk_<capture>_summary.csv`, `_detail.json`, figure |
| `tls13_prof.py` | serial log of a `TLS13_PROF=1` image | per-function handshake profile |
| `tls13_pcprof.py` | same log + its ELF | PC-sample profile per function (needs `arm-none-eabi-nm`, or `ARM_NM`) |

## Reports

`build_*.py` write the PDFs in the repository root from the files in `results/`:

| Script | PDF |
|---|---|
| `build_hannes_overall_report.py` | `PQC_REPORT_HANNES.pdf`: operations, TLS 1.3 grid, build settings, SecureMark-V2 |
| `build_pq_grid_report.py` | `PQC_COMPARISON_REPORT.pdf` |
| `build_tls13_report.py` | `PQC_TLS13_REPORT.pdf` |
| `build_energy_report.py` | `PQC_ENERGY_REPORT.pdf` |
| `build_overview_report.py` | `THESIS_STATUS_OVERVIEW.pdf` |
