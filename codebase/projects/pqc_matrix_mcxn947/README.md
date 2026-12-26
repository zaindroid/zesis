# PQC operation matrix on the FRDM-MCXN947

Time, energy, stack and heap for every ML-KEM and ML-DSA parameter set in three
libraries on one Cortex-M33 (150 MHz), plus the classical operations they replace.

| | Parameter sets | Libraries |
|---|---|---|
| ML-KEM | 512, 768, 1024 (keypair, encaps, decaps) | wolfSSL 5.9.2, PQClean clean C, pqm4 m4fspeed |
| ML-DSA | 44, 65, 87 (keygen, sign, verify) | wolfSSL 5.9.2, PQClean clean C, pqm4 m4f |
| Classical | X25519, P-256 ECDH, ECDSA P-256 | wolfSSL 5.9.2 |

All libraries are compiled at -O2 with the same flags and linked into one image,
so they share the same board, clock, memory layout and loop.

## Result (C build of wolfSSL, mean per operation, 3.3 V)

| Set | Library | keypair / keygen | encaps / sign | decaps / verify |
|---|---|---|---|---|
| ML-KEM-512 | wolfSSL | 4.45 ms / 245 µJ | 3.85 ms / 210 µJ | 5.08 ms / 277 µJ |
| | PQClean | 5.31 ms / 281 µJ | 6.14 ms / 321 µJ | 7.37 ms / 382 µJ |
| | pqm4 | 3.02 ms / 151 µJ | 3.04 ms / 152 µJ | 3.34 ms / 167 µJ |
| ML-KEM-768 | wolfSSL | 7.14 ms / 393 µJ | 6.46 ms / 353 µJ | 8.24 ms / 446 µJ |
| | PQClean | 8.78 ms / 465 µJ | 10.02 ms / 525 µJ | 11.65 ms / 605 µJ |
| | pqm4 | 4.90 ms / 245 µJ | 5.04 ms / 253 µJ | 5.41 ms / 272 µJ |
| ML-KEM-1024 | wolfSSL | 11.20 ms / 618 µJ | 10.32 ms / 568 µJ | 12.66 ms / 695 µJ |
| | PQClean | 13.84 ms / 730 µJ | 15.30 ms / 801 µJ | 17.37 ms / 905 µJ |
| | pqm4 | 7.74 ms / 389 µJ | 7.85 ms / 394 µJ | 8.32 ms / 418 µJ |
| ML-DSA-44 | wolfSSL | 14.63 ms / 828 µJ | 37.58 ms / 2094 µJ | 14.30 ms / 804 µJ |
| | PQClean | 17.71 ms / 962 µJ | 50.58 ms / 2742 µJ | 18.27 ms / 993 µJ |
| | pqm4 | 10.70 ms / 542 µJ | 27.72 ms / 1413 µJ | 10.89 ms / 560 µJ |
| ML-DSA-65 | wolfSSL | 25.26 ms / 1434 µJ | 57.14 ms / 3181 µJ | 24.33 ms / 1372 µJ |
| | PQClean | 31.17 ms / 1714 µJ | 102.72 ms / 5669 µJ | 30.83 ms / 1692 µJ |
| | pqm4 | 18.96 ms / 965 µJ | 50.44 ms / 2592 µJ | 18.68 ms / 956 µJ |
| ML-DSA-87 | wolfSSL | 43.37 ms / 2467 µJ | 74.43 ms / 4166 µJ | 42.18 ms / 2384 µJ |
| | PQClean | 52.75 ms / 2885 µJ | 116.29 ms / 6350 µJ | 52.98 ms / 2913 µJ |
| | pqm4 | 32.16 ms / 1640 µJ | 62.30 ms / 3217 µJ | 32.45 ms / 1661 µJ |

Classical (wolfSSL): X25519 keygen 10.66 ms, X25519 shared secret 10.57 ms,
P-256 keygen 12.22 ms, P-256 ECDH 24.23 ms, ECDSA sign 16.96 ms, ECDSA verify 26.46 ms.

- pqm4 is the fastest library at every size, PQClean the slowest.
- Current while computing depends on the code: about 15.2 mA for pqm4 and the
  wolfSSL assembly build, 16-17 mA for compiled C. Within one library energy
  follows run time.
- Keys, ciphertexts and signatures are cross-checked between the libraries at
  boot: 36 checks in the C build and 15 in the assembly build, all pass (the
  `M,xcheck` lines at the top of each log).
- pqm4 ML-DSA needs a large stack (ML-DSA-87 sign: 105 KB); the image reserves
  0x22000 bytes and records the peak per operation.

## Layout

| Path | Contents |
|---|---|
| `suite.c` | the benchmark: bursts of each operation at 150 MHz, 12 MHz gaps between them for the PPK2, cross-checks, stack and heap peaks |
| `pool_alloc.c` | static heap pool (malloc/free are wrapped onto it) |
| `build_pqm4_blobs.sh` | builds one renamed object per pqm4 scheme into `pqm4_blobs/` |
| `pqm4_upstream_common/` | pqm4's own `fips202.c` with its Keccak assembly, from the pqm4 repository |
| `CMakeLists.txt` | `MATRIX_WOLF_ASM`, `MATRIX_SET`, `MATRIX_DIAG512` options |
| `frdmmcxn947_cm33_core0/` | board files from the MCUXpresso hello_world example |
| `results/serial_matrix_energy_c.txt` | serial log of the C-build energy run (all three libraries) |
| `results/serial_matrix_energy_asm.txt` | serial log of the wolfSSL assembly-build energy run |
| `../../../results/energy/matrix_*` | the tables derived from these logs (see `results/energy/README.md`) |

## Requirements

| Item | Version used |
|---|---|
| Board | FRDM-MCXN947, core 0, 150 MHz PLL |
| MCUXpresso SDK | 2026.09.00-pvw1, in `codebase/sdk/mcuxsdk/mcuxsdk` |
| Toolchain | Arm GNU Toolchain 14.2.rel1 (`arm-none-eabi-gcc`), CMake 4.0, Ninja 1.13 |
| Flashing | NXP LinkServer 26.6 |
| wolfSSL | 5.9.2, commit `0ee11c71ac`, in `codebase/wolfssl` |
| PQClean | commit `202a8f96`, in `codebase/PQClean` |
| pqm4 | commit `cc2c1b9`, in `codebase/pqm4` |
| Energy | Nordic PPK2 in ammeter mode, J24 jumper removed |

## Reproducing

**1. wolfSSL libraries** (shared with `../tls13_mcxn947`):

```bash
cd codebase/projects/tls13_mcxn947/wolfssl-tls
TC=../../securemark_v2_pqc/arm-none-eabi.cmake
cmake -G Ninja -S . -B build_specc -DCMAKE_TOOLCHAIN_FILE=$TC -DTLS13_SP_ECC=1
cmake -G Ninja -S . -B build_asm   -DCMAKE_TOOLCHAIN_FILE=$TC -DTLS13_SP_ECC=1 -DTLS13_ASM=1
cmake --build build_specc && cmake --build build_asm
```

**2. pqm4 objects:**

```bash
cd codebase/projects/pqc_matrix_mcxn947
bash build_pqm4_blobs.sh          # arm-none-eabi-gcc on PATH, or TC=<toolchain bin dir>
```

**3. Firmware** (`ARMGCC_DIR` must point to the toolchain root):

```bash
export ARMGCC_DIR=<arm-gnu-toolchain-14.2.rel1 root>
SDK=$(realpath ../../sdk/mcuxsdk/mcuxsdk)
COMMON="-DCMAKE_TOOLCHAIN_FILE=$SDK/cmake/toolchain/armgcc.cmake -DSdkRootDirPath=$SDK \
        -Dboard=frdmmcxn947 -Dcore_id=cm33_core0 -DCONFIG_TOOLCHAIN=armgcc -DCMAKE_BUILD_TYPE=debug"
cmake -G Ninja -S . -B b_c   $COMMON -DMATRIX_SET=0 -DMATRIX_WOLF_ASM=0   # all three libraries
cmake -G Ninja -S . -B b_asm $COMMON -DMATRIX_SET=1 -DMATRIX_WOLF_ASM=1   # wolfSSL assembly
cmake --build b_c && cmake --build b_asm
```

`CMAKE_BUILD_TYPE=debug` only selects the SDK's debug startup; the code is compiled at -O2.

**4. Flash and record** (PPK2 on COM4, board serial on COM9; see `tools/README.md`
for the wiring and the replug step):

```bash
LinkServer flash MCXN947:FRDM-MCXN947 load b_c/pqc_matrix_cm33_core0.elf
python tools/serial_log.py COM9 1400 serial_matrix_energy_c.txt &
python tools/ppk2_capture.py --label matrix_energy --seconds 1380 --npz --port COM4
```

**5. Tables:**

```bash
python tools/matrix_summary.py codebase/projects/pqc_matrix_mcxn947/results/serial_matrix_energy_c.txt \
       results/energy/matrix_ops_c.csv --build c
python tools/ppk_suite.py "energy resulkts/ppk_matrix_energy_<timestamp>.npz" \
       codebase/projects/pqc_matrix_mcxn947/results/serial_matrix_energy_c.txt \
       --out results/energy --label matrix_energy_c
```

Same for the assembly build with `--build asm` and `--label matrix_energy_asm`.
The raw PPK2 capture (`.npz`, 30-150 MB) stays in `energy resulkts/` and is not in git.
