# ML-KEM / ML-DSA energy on the FRDM-MCXN947 (PPK2)

Energy per operation measured with a Nordic PPK2 in ammeter mode across J24
(the MCU supply jumper), on the Cortex-M33 at 150 MHz. Two firmware images:

| Image | Source | What it runs |
|---|---|---|
| ML-KEM-768 burst | `main.c` | bursts of 500 keypair + encapsulate with one library per image (`USE_WOLFSSL=1` wolfSSL, `0` PQClean); D0 (P0_29) high during each burst |
| Energy suite | `suite.c` (`ENERGY_SUITE=ON`) | 19 operations in one image: ML-KEM-768 (wolfSSL and PQClean), ML-DSA-44/65/87 and P-256 (wolfSSL) |

The all-sizes, three-library version of this suite is `../pqc_matrix_mcxn947`.

## Result

ML-KEM-768 burst images (500 keypair + encapsulate per burst, 3.3 V):

| Library | ms per keypair + encaps | µJ per keypair + encaps | current | bursts |
|---|---|---|---|---|
| wolfSSL | 13.28 | 721 | 16.4 mA | 9 |
| PQClean | 18.87 | 986 | 15.8 mA | 3 |

Energy suite (`results/energy/suite_run1_summary.json`):

| Operation | ms | µJ | mA |
|---|---|---|---|
| wolfSSL ML-KEM-768 keypair / encaps / decaps | 5.69 / 6.37 / 8.25 | 309 / 346 / 447 | 16.4-16.5 |
| PQClean ML-KEM-768 keypair / encaps / decaps | 8.78 / 10.07 / 11.69 | 472 / 536 / 617 | 16.0-16.3 |
| wolfSSL ML-DSA-44 keygen / sign / verify | 14.52 / 35.83 / 14.29 | 810 / 1967 / 794 | 16.6-16.9 |
| wolfSSL ML-DSA-65 keygen / sign / verify | 25.14 / 59.02 / 24.33 | 1405 / 3243 / 1355 | 16.7-16.9 |
| wolfSSL ML-DSA-87 keygen / sign / verify | 43.24 / 78.55 / 42.18 | 2419 / 4330 / 2354 | 16.7-17.0 |
| wolfSSL P-256 keygen / ECDH / ECDSA sign / verify | 12.19 / 24.24 / 16.89 / 26.45 | 673 / 1307 / 921 / 1423 | 16.3-16.7 |

The wolfSSL keypair here is `MakeKey` only; the SecureMark-V2 harness also
encodes the keys (7.01 ms). Messages signed are 32 bytes. Each burst is 2 s of
one operation; 2-3 bursts per operation in this run.

## Layout

| Path | Contents |
|---|---|
| `main.c` | ML-KEM-768 burst firmware (also `MLKEM_ENERGY_MODE` and `MLKEM_ACTIVITY_MODE` variants) |
| `suite.c` | energy suite: 0.5 s busy-wait, 2 s burst, status line, 1 s at 12 MHz between operations |
| `pool_alloc.c`, `dwt.h` | static heap pool, DWT cycle counter |
| `pqclean/` | PQClean ML-KEM-768 clean C (same copy as `pqc_bench_zephyr/pqclean/mlkem768`) |
| `capture_energy.py` | stand-alone PPK2 capture for the burst firmware |
| `frdmmcxn947_cm33_core0/` | board files from the MCUXpresso hello_world example |
| `results/serial_suite_run1.txt` | serial log of the suite energy run |

wolfSSL comes from the SecureMark-V2 library build
(`../securemark_v2_pqc/wolfssl-m33/build/libwolfssl_crypto.a`, wolfSSL 5.9.2, -O2).

## Reproducing

```bash
cd codebase/projects/pqc_energy_mcxn947
export ARMGCC_DIR=<arm-gnu-toolchain-14.2.rel1 root>
SDK=$(realpath ../../sdk/mcuxsdk/mcuxsdk)
COMMON="-DCMAKE_TOOLCHAIN_FILE=$SDK/cmake/toolchain/armgcc.cmake -DSdkRootDirPath=$SDK \
        -Dboard=frdmmcxn947 -Dcore_id=cm33_core0 -DCONFIG_TOOLCHAIN=armgcc -DCMAKE_BUILD_TYPE=debug"
cmake -G Ninja -S . -B b_wolf     $COMMON -DUSE_WOLFSSL=1
cmake -G Ninja -S . -B b_pqclean  $COMMON -DUSE_WOLFSSL=0
cmake -G Ninja -S . -B b_suite    $COMMON -DUSE_WOLFSSL=1 -DENERGY_SUITE=ON
cmake --build b_suite
LinkServer flash MCXN947:FRDM-MCXN947 load b_suite/mlkem_bench_cm33_core0.elf
```

Capture (wiring and replug step in `tools/README.md`), then analyse:

```bash
python tools/serial_log.py COM9 660 serial_suite_run1.txt &
python tools/ppk2_capture.py --label suite --seconds 600 --npz --port COM4
python tools/ppk_suite.py "energy resulkts/ppk_suite_<timestamp>.npz" \
       codebase/projects/pqc_energy_mcxn947/results/serial_suite_run1.txt --label suite_run1

# burst images: one CSV per library, then
python tools/ppk_energy.py "energy resulkts/ppk_wolfssl_mlkem768_<timestamp>.csv" --ops 500 --label wolfssl_mlkem768
```

Outputs go to `results/energy/` (see `results/energy/README.md`). The raw PPK2
captures stay in `energy resulkts/` and are not in git.
