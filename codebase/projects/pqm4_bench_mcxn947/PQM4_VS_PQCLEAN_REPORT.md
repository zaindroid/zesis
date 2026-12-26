# Cross-Library PQC Benchmark — PQClean (clean) vs pqm4 (M-profile optimized) on Cortex-M33

**Board:** FRDM-MCXN947, Cortex-M33 @ 150 MHz, single core, bare metal
**Libraries:** PQClean `clean` (reference C, commit 202a8f96) vs pqm4
`m4fspeed` / `m4f` (hand-written Thumb-2 assembly for NTT, basemul, matacc and
Keccak, commit cc2c1b9), both at -O2
**Method:** DWT cycle counter, mean over 450–3,000 operations per entry, stack
by painting (`codebase/projects/pqc_matrix_mcxn947`,
`results/energy/matrix_ops_c.csv`)

## The question

How do PQC algorithms perform on modern IoT hardware (Cortex-M33), and what does
optimisation buy? pqm4 is the canonical M-profile-optimised PQC library,
written for the Cortex-M4F. Does it run on the newer M33, and how much faster is
it than the clean reference?

## Measured results (Cortex-M33 @ 150 MHz)

| level | op | PQClean clean (ms) | pqm4 (ms) | speedup |
|---|---|---|---|---|
| ML-KEM-512 | keypair | 5.31 | **3.02** | **1.76×** |
| ML-KEM-512 | encaps | 6.14 | **3.04** | **2.02×** |
| ML-KEM-512 | decaps | 7.37 | **3.34** | **2.21×** |
| ML-KEM-768 | keypair | 8.78 | **4.90** | **1.79×** |
| ML-KEM-768 | encaps | 10.02 | **5.04** | **1.99×** |
| ML-KEM-768 | decaps | 11.65 | **5.41** | **2.15×** |
| ML-KEM-1024 | keypair | 13.84 | **7.74** | **1.79×** |
| ML-KEM-1024 | encaps | 15.30 | **7.85** | **1.95×** |
| ML-KEM-1024 | decaps | 17.37 | **8.32** | **2.09×** |
| ML-DSA-44 | keygen | 17.71 | **10.70** | **1.66×** |
| ML-DSA-44 | sign | 50.58 | **27.72** | **1.82×** |
| ML-DSA-44 | verify | 18.27 | **10.89** | **1.68×** |
| ML-DSA-65 | keygen | 31.17 | **18.96** | **1.64×** |
| ML-DSA-65 | sign | 102.72 | **50.44** | **2.04×** |
| ML-DSA-65 | verify | 30.83 | **18.68** | **1.65×** |
| ML-DSA-87 | keygen | 52.75 | **32.16** | **1.64×** |
| ML-DSA-87 | sign | 116.29 | **62.30** | **1.87×** |
| ML-DSA-87 | verify | 52.98 | **32.45** | **1.63×** |

ML-DSA signing repeats internally until a candidate signature passes its checks,
so its time varies from call to call; the sign rows are means.

## Key findings

1. **pqm4 runs correctly on the M33 at every size.** Its keys, ciphertexts and
   signatures are accepted by wolfSSL and PQClean, and theirs by pqm4 (36
   cross-checks, 20 runs each, no failure).
2. **The M-profile optimisation is worth about 2×:** 1.8–2.2× over the clean
   reference on ML-KEM and 1.6–2.0× on ML-DSA.
3. **pqm4 is also faster than wolfSSL's C build:** ML-KEM-768 encapsulation
   5.04 ms against 6.46 ms. wolfSSL's Thumb-2 assembly build (4.68 ms) is the
   only contender in the same range.
4. **pqm4 needs a lot of stack.** It keeps all state on the stack: ML-DSA-44
   keygen 37.4 KB and sign 43.8 KB, ML-DSA-87 sign 105.3 KB (the matrix firmware
   reserves 136 KB). On the M33 a shortage is caught by the stack-limit register
   as a `UFSR.STKOF` fault (see `results/PQM4_M4F_M33_POSTMORTEM.md`).

## Build requirements

- **pqm4's own `mupq/common/fips202.c`** with its assembly Keccak
  (`pqm4/common/keccakf1600.S`). PQClean's version of `fips202.c` allocates the
  SHA-3 state on the heap and needs a matching free that pqm4's code does not
  call, so the two must not be mixed. A copy of the upstream file is kept in
  `pqc_matrix_mcxn947/pqm4_upstream_common/`.
- **8-byte-aligned ML-KEM twiddle tables** (`ntt.c`).
- **Enough stack** for the largest operation used (see above).

## Practical takeaway

On the M33, pqm4 is the fastest ML-KEM and ML-DSA implementation measured and can
be used as is, provided the stack budget is planned for it. Inside a TLS 1.3
handshake its lead shrinks, because the rest of the handshake (hashing, record
protection, memory management) is the same for every library
(`PQC_COMPARISON_REPORT.pdf`).

## Files

- `codebase/projects/pqc_matrix_mcxn947/` — firmware for all sizes and libraries
- `results/energy/matrix_ops_c.csv`, `matrix_ops_asm.csv` — measurements
- `results/energy/matrix_energy_*` — energy per operation
- pqm4 sources: `codebase/pqm4/` (resolved symlinks, aligned twiddles)
