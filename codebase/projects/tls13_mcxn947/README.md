# TLS 1.3 handshakes with ML-KEM and ML-DSA on the FRDM-MCXN947

A complete TLS 1.3 handshake (wolfSSL 5.9.2) with client and server on one
Cortex-M33 at 150 MHz, connected through memory. Every handshake is timed per
side with the DWT cycle counter, its bytes are counted in each direction, peak
heap and stack are recorded, and one 64-byte record goes each way afterwards so
only working sessions count. With the PPK2 the same firmware gives energy per
handshake.

Cipher suite TLS_AES_128_GCM_SHA256 throughout. The client verifies the server
certificate and CertificateVerify; there is no client authentication.
Certificates are wolfSSL's own test certificates (P-256 from `certs_test.h`,
self-signed ML-DSA-44/65/87 from `wolfssl/certs/mldsa/`).

## Result: pure post-quantum grid against classical

Assembly build of wolfSSL without SHA-384/512 (`TLS13_PQLIB=1`). PQClean and
pqm4 are plugged into the same handshake through wolfSSL's crypto callbacks, so
the TLS code is identical for all three. Time: median of 120-130 handshakes,
client plus server. Energy: median of 50-70 captured handshakes at 3.3 V.

| Pairing | wolfSSL | PQClean | pqm4 | bytes c→s / s→c | heap KB |
|---|---|---|---|---|---|
| X25519 + ECDSA P-256 | 58.1 ms / 2.98 mJ | | | 187 / 995 | 20 |
| P-256 ECDHE + ECDSA P-256 | 76.2 ms / 3.92 mJ | | | 220 / 1030 | 20 |
| ML-KEM-512 + ML-DSA-44 | 87.2 ms / 4.42 mJ | 131.7 ms / 6.91 mJ | 86.9 ms / 4.46 mJ | 955 / 7517 | 72 |
| ML-KEM-512 + ML-DSA-65 | 126.8 ms / 6.18 mJ | 195.3 ms / 10.55 mJ | 115.4 ms / 5.82 mJ | 955 / 9935 | 100 |
| ML-KEM-512 + ML-DSA-87 | 179.7 ms / 9.11 mJ | 267.8 ms / 14.06 mJ | 169.7 ms / 8.41 mJ | 955 / 13211 | 143 |
| ML-KEM-768 + ML-DSA-44 | 94.9 ms / 4.82 mJ | 153.0 ms / 8.17 mJ | 90.7 ms / 4.66 mJ | 1339 / 7837 | 74 |
| ML-KEM-768 + ML-DSA-65 | 129.2 ms / 6.53 mJ | 204.6 ms / 10.89 mJ | 127.7 ms / 6.50 mJ | 1339 / 10255 | 102 |
| ML-KEM-768 + ML-DSA-87 | 188.2 ms / 9.51 mJ | 284.1 ms / 15.29 mJ | 176.1 ms / 8.81 mJ | 1339 / 13531 | 145 |
| ML-KEM-1024 + ML-DSA-44 | 105.4 ms / 5.33 mJ | 161.4 ms / 8.63 mJ | 105.1 ms / 5.37 mJ | 1723 / 8317 | 76 |
| ML-KEM-1024 + ML-DSA-65 | 150.6 ms / 7.41 mJ | 224.4 ms / 11.79 mJ | 137.8 ms / 7.01 mJ | 1723 / 10735 | 104 |
| ML-KEM-1024 + ML-DSA-87 | 190.5 ms / 9.63 mJ | 301.8 ms / 16.26 mJ | 186.6 ms / 9.47 mJ | 1723 / 14011 | 147 |

- pqm4 and wolfSSL are within a few percent; PQClean is about 1.6x slower.
- The cheapest pure-PQ handshake (ML-KEM-512/768 + ML-DSA-44) costs about 1.5x
  the X25519 handshake and 1.2x the P-256 one; ML-DSA is the main cost.
- The crypto-callback path itself adds about 0.4 ms (`@wolfssl_cb` rows).
- Server time varies by ±15-60 ms with ML-DSA because signing time varies per signature.

## Build settings change the answer

The same handshakes in four wolfSSL builds (`results/tls13/tls13_{sha_all,sha256_only,asm_sha_all,asm_sha256_only}.csv`)
give a post-quantum/classical ratio between 0.97x and 1.95x. Two settings matter:

- `examples/configs/user_settings_pq.h` keeps SHA-384 and SHA-512, and wolfSSL
  then hashes every handshake message three times. Post-quantum messages are
  8-14x larger, so this hits them hardest (+26 ms on ML-KEM-768 + ML-DSA-65).
- `WOLFSSL_NO_ASM` in that config turns off the Thumb-2 assembly for AES, SHA
  and the ECC code. Removing `WOLFSSL_NO_ASM` alone changes nothing; the
  assembly needs `WOLFSSL_ARMASM`, `WOLFSSL_ARMASM_THUMB2`,
  `WOLFSSL_ARMASM_INLINE` and `WOLFSSL_ARM_ARCH 7` (see `wolfssl-tls/user_settings.h`).

The profiler build (`TLS13_PROF=1`) attributes handshake time to wolfSSL
functions (`results/tls13/tls13_profile.csv`, `tls13_pc_profile.csv`).

## Layout

| Path | Contents |
|---|---|
| `main.c` | handshake driver, based on wolfSSL's `examples/tls13/tls13_memio.c` |
| `pqlib.c`, `pqlib.h` | crypto callbacks that run ML-KEM / ML-DSA on PQClean or pqm4 |
| `prof.c`, `prof.h` | per-function cycle counters and PC sampling (`TLS13_PROF=1`) |
| `pool_alloc.c` | static heap pool with high-water mark |
| `certs/gen_certs_h.py`, `certs/tls13_certs.h` | ML-DSA test certificates as C arrays |
| `wolfssl-tls/` | `CMakeLists.txt` and `user_settings.h` for `libwolfssl_tls13.a` |
| `frdmmcxn947_cm33_core0/` | board files from the MCUXpresso hello_world example |
| `results/serial_*.txt` | raw serial logs (host timestamp, tab, line) |

## Firmware variants

| Build dir | wolfSSL library | Firmware options | Serial log | Table in `results/tls13/` |
|---|---|---|---|---|
| `b_tls` | `build` | (defaults) | `serial_tls13_run1.txt` | `tls13_pq_ref.csv` |
| `b_tls_specc` | `build_specc` | `TLS13_SP_ECC=1` | `serial_tls13_specc_run1.txt` | `tls13_pq_ref_sp_ecc.csv`, `tls13_sha_all.csv`* |
| `b_tls_energy` | `build_specc` | `TLS13_SP_ECC=1 TLS13_ENERGY=1` | `serial_tls13_energy6.txt` | `tls13_pq_ref_sp_ecc_v2.csv`, `ppk_tls13_energy6_*` |
| `b_tls_nosha512` | `build_specc_nosha512` | `TLS13_SP_ECC=1 TLS13_NO_SHA512=1` | `serial_tls13_sha256_only.txt` | `tls13_sha256_only.csv` |
| `b_tls_asm` | `build_asm` | `TLS13_SP_ECC=1 TLS13_ASM=1` | `serial_tls13_asm_sha_all.txt` | `tls13_asm_sha_all.csv` |
| `b_tls_asm_nosha512` | `build_asm_nosha512` | `TLS13_SP_ECC=1 TLS13_ASM=1 TLS13_NO_SHA512=1` | `serial_tls13_asm_sha256_only.txt` | `tls13_asm_sha256_only.csv` |
| `b_tls_prof` | `build_specc` | `TLS13_SP_ECC=1 TLS13_PROF=1` | `serial_tls13_prof2.txt`, `serial_tls13_prof3.txt` | `tls13_profile.csv`, `tls13_pc_profile.csv` |
| `b_tls_pqlib` | `build_asm_nosha512_cb` | `TLS13_SP_ECC=1 TLS13_PQLIB=1` | `serial_tls_grid_timing.txt` | `tls13_grid_timing.csv` |
| `b_tls_pqlib_energy` | `build_asm_nosha512_cb` | `TLS13_SP_ECC=1 TLS13_PQLIB=1 TLS13_ENERGY=1` | `serial_grid_energy.txt` | `ppk_grid_energy_*` |

\* `serial_tls13_sha_all.txt` is the `b_tls_specc` build after the client timer was moved to cover
key-share generation. `serial_tls13_run1.txt` and `serial_tls13_specc_run1.txt` were recorded
before that change, so their client times leave out key-share generation (3-19 ms);
use `tls13_sha_all.csv` and `tls13_pq_ref_sp_ecc_v2.csv` for complete handshake times.

## Requirements

| Item | Version used |
|---|---|
| Board | FRDM-MCXN947, core 0, 150 MHz PLL |
| MCUXpresso SDK | 2026.09.00-pvw1, in `codebase/sdk/mcuxsdk/mcuxsdk` |
| Toolchain | Arm GNU Toolchain 14.2.rel1, CMake 4.0, Ninja 1.13 |
| Flashing | NXP LinkServer 26.6 |
| wolfSSL | 5.9.2, commit `0ee11c71ac`, in `codebase/wolfssl` |
| PQClean / pqm4 | `202a8f96` / `cc2c1b9` (only for `TLS13_PQLIB=1`) |
| Python | 3.13 with `pyserial`, `numpy`, `ppk2-api` (capture and analysis) |

## Reproducing

**1. wolfSSL library** (pick the variant from the table above):

```bash
cd codebase/projects/tls13_mcxn947/wolfssl-tls
TC=../../securemark_v2_pqc/arm-none-eabi.cmake
cmake -G Ninja -S . -B build_asm_nosha512_cb -DCMAKE_TOOLCHAIN_FILE=$TC \
      -DTLS13_SP_ECC=1 -DTLS13_ASM=1 -DTLS13_NO_SHA512=1 -DTLS13_CRYPTO_CB=1
cmake --build build_asm_nosha512_cb
```

Other variants: `build` (no options), `build_specc` (`-DTLS13_SP_ECC=1`),
`build_specc_nosha512` (`+ -DTLS13_NO_SHA512=1`), `build_asm` (`-DTLS13_SP_ECC=1 -DTLS13_ASM=1`),
`build_asm_nosha512` (`+ -DTLS13_NO_SHA512=1`).

**2. pqm4 objects** (only for `TLS13_PQLIB=1`): `bash ../pqc_matrix_mcxn947/build_pqm4_blobs.sh`

**3. Firmware:**

```bash
cd codebase/projects/tls13_mcxn947
export ARMGCC_DIR=<arm-gnu-toolchain-14.2.rel1 root>
SDK=$(realpath ../../sdk/mcuxsdk/mcuxsdk)
cmake -G Ninja -S . -B b_tls_pqlib \
      -DCMAKE_TOOLCHAIN_FILE=$SDK/cmake/toolchain/armgcc.cmake -DSdkRootDirPath=$SDK \
      -Dboard=frdmmcxn947 -Dcore_id=cm33_core0 -DCONFIG_TOOLCHAIN=armgcc -DCMAKE_BUILD_TYPE=debug \
      -DTLS13_SP_ECC=1 -DTLS13_PQLIB=1
cmake --build b_tls_pqlib
LinkServer flash MCXN947:FRDM-MCXN947 load b_tls_pqlib/tls13_bench_cm33_core0.elf
```

`CMAKE_BUILD_TYPE=debug` only selects the SDK's debug startup; the code is compiled at -O2.

**4. Timing run** (J24 jumper on, board on USB):

```bash
python tools/serial_log.py COM9 1000 serial_tls_grid_timing.txt
python tools/tls13_summary.py serial_tls_grid_timing.txt results/tls13/tls13_grid_timing.csv
```

**5. Energy run** (`TLS13_ENERGY=1` firmware, PPK2 wiring and replug step in `tools/README.md`):

```bash
python tools/serial_log.py COM9 1300 serial_grid_energy.txt &
python tools/ppk2_capture.py --label grid_energy --seconds 1200 --npz --port COM4
python tools/ppk_tls13.py "energy resulkts/ppk_grid_energy_<timestamp>.npz" serial_grid_energy.txt
```

**6. Profile** (`TLS13_PROF=1` firmware):

```bash
python tools/tls13_prof.py results/serial_tls13_prof2.txt results/tls13/tls13_profile.csv
python tools/tls13_pcprof.py results/serial_tls13_prof3.txt b_tls_prof/tls13_bench_cm33_core0.elf \
       results/tls13/tls13_pc_profile.csv            # arm-none-eabi-nm on PATH, or ARM_NM=<path>
```

Running the analysis scripts on the logs in `results/` reproduces the tables in
`results/tls13/` exactly. The raw PPK2 captures (`.npz`, 30-150 MB) stay in
`energy resulkts/` and are not in git.
