# results/tls13

TLS 1.3 handshakes on the FRDM-MCXN947, client and server on one Cortex-M33 at
150 MHz (`codebase/projects/tls13_mcxn947`). Serial logs are in that project's
`results/` folder; raw PPK2 captures stay in `energy resulkts/` (not in git).

| File | Firmware build | Made by | From |
|---|---|---|---|
| `tls13_grid_timing.csv` | `b_tls_pqlib` | `tools/tls13_summary.py` | `serial_tls_grid_timing.txt` |
| `ppk_grid_energy_20261225T151320_summary.csv`, `_detail.json`, `.png` | `b_tls_pqlib_energy` | `tools/ppk_tls13.py` | `serial_grid_energy.txt` + `ppk_grid_energy_20261225T151320.npz` |
| `tls13_sha_all.csv` | `b_tls_specc` | `tools/tls13_summary.py` | `serial_tls13_sha_all.txt` |
| `tls13_sha256_only.csv` | `b_tls_nosha512` | `tools/tls13_summary.py` | `serial_tls13_sha256_only.txt` |
| `tls13_asm_sha_all.csv` | `b_tls_asm` | `tools/tls13_summary.py` | `serial_tls13_asm_sha_all.txt` |
| `tls13_asm_sha256_only.csv` | `b_tls_asm_nosha512` | `tools/tls13_summary.py` | `serial_tls13_asm_sha256_only.txt` |
| `tls13_pq_ref_sp_ecc_v2.csv` | `b_tls_energy` | `tools/tls13_summary.py` | `serial_tls13_energy6.txt` |
| `ppk_tls13_energy6_20261225T103944_summary.csv`, `_detail.json`, `.png` | `b_tls_energy` | `tools/ppk_tls13.py` | `serial_tls13_energy6.txt` + `ppk_tls13_energy6_20261225T103944.npz` |
| `tls13_pq_ref.csv` | `b_tls` | `tools/tls13_summary.py` | `serial_tls13_run1.txt` |
| `tls13_pq_ref_sp_ecc.csv` | `b_tls_specc` | `tools/tls13_summary.py` | `serial_tls13_specc_run1.txt` |
| `tls13_profile.csv` | `b_tls_prof` | `tools/tls13_prof.py` | `serial_tls13_prof2.txt` |
| `tls13_pc_profile.csv` | `b_tls_prof` | `tools/tls13_pcprof.py` (+ ELF) | `serial_tls13_prof3.txt` |
| `fig_tls_*.png` | | `tools/build_tls13_report.py` | the files above |

`tls13_pq_ref.csv` and `tls13_pq_ref_sp_ecc.csv` were recorded before the client
timer covered key-share generation; their client times are 3-19 ms short.

## Columns (`tls13_summary.py`)

- `client_ms_median`, `server_ms_median`, `total_ms_median`: DWT time in
  `wolfSSL_connect` / `wolfSSL_accept`, median over handshakes.
- `server_ms_sd`, `total_ms_p95`: spread (ML-DSA signing time varies per signature).
- `c2s_bytes`, `s2c_bytes`: TLS record bytes per direction.
- `heap_peak_bytes`: pool high-water mark during the handshake; `ctx_heap_bytes`:
  heap held by the certificate and key; `stack_peak_bytes`: painted-stack peak.
- Energy files: `energy_mJ_median` is mean current × 3.3 V × handshake block
  time; `energy_above_busywait_mJ_median` subtracts the test firmware's busy-wait.
