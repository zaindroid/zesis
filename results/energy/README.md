# results/energy

Per-operation time and energy on the FRDM-MCXN947 (Cortex-M33, 150 MHz, 3.3 V).
Every file here is produced by a script in `tools/` from a serial log in the
project's `results/` folder and, for energy, a raw PPK2 capture in
`energy resulkts/` (not in git, 30-150 MB each).

| File | Made by | From |
|---|---|---|
| `matrix_ops_c.csv` | `tools/matrix_summary.py ... --build c` | `codebase/projects/pqc_matrix_mcxn947/results/serial_matrix_energy_c.txt` |
| `matrix_ops_asm.csv` | `tools/matrix_summary.py ... --build asm` | `codebase/projects/pqc_matrix_mcxn947/results/serial_matrix_energy_asm.txt` |
| `matrix_energy_c_summary.json`, `_bursts.csv`, `.png` | `tools/ppk_suite.py ... --label matrix_energy_c` | `serial_matrix_energy_c.txt` + `ppk_matrix_energy_20261225T145100.npz` |
| `matrix_energy_asm_summary.json`, `_bursts.csv`, `.png` | `tools/ppk_suite.py ... --label matrix_energy_asm` | `serial_matrix_energy_asm.txt` + `ppk_matrix_energy_20261225T145100.npz` |
| `suite_run1_summary.json`, `_bursts.csv`, `.png` | `tools/ppk_suite.py ... --label suite_run1` | `codebase/projects/pqc_energy_mcxn947/results/serial_suite_run1.txt` + `ppk_suite_20261224T111057.npz` |
| `wolfssl_mlkem768.json`, `_psd.npz`, `.png` | `tools/ppk_energy.py --ops 500 --label wolfssl_mlkem768` | `ppk_wolfssl_mlkem768_20261224T103801.csv` |
| `pqclean_mlkem768.json`, `_psd.npz`, `.png` | `tools/ppk_energy.py --ops 500 --label pqclean_mlkem768` | `ppk_pqclean_mlkem768_20261224T105109.csv` |
| `fig_*.png` | `tools/build_energy_report.py` | the files above |

Both matrix runs come from one capture: the C image ran first, then the
assembly image was flashed into the same recording.

## Columns

- `ms_per_op`, `ms_mean`: DWT cycles / operations / 150 MHz.
- `uj_per_op`: mean current during the burst × 3.3 V × burst time / operations.
- `net_uj_per_op`: the same minus the busy-wait current measured just before the
  burst. The busy-wait is the test firmware spinning, so quote `uj_per_op`.
- `i_burst_ma`, `i_base_ma`: mean current in the burst and in the busy-wait.
- `stack_B`, `heap_B`: peak stack (painted-stack scan) and pool high-water mark.
