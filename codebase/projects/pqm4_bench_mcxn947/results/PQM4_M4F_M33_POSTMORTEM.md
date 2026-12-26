# pqm4 M4F assembly on the Cortex-M33: stack requirements and the STKOF fault (hardware-verified)

**Board:** FRDM-MCXN947 (MCXN947, Cortex-M33 @ 150 MHz), bare metal.
**Library:** pqm4 `m4fspeed` / `m4f`, -O2, with pqm4's own SHA-3 code and
assembly Keccak.

## Result

pqm4's hand-written Cortex-M4F assembly runs correctly on the Cortex-M33 at
every ML-KEM and ML-DSA size. Its outputs agree with wolfSSL and PQClean in 36
cross-checks, 20 runs each (`codebase/projects/pqc_matrix_mcxn947`), and it is
the fastest of the three libraries (`../PQM4_VS_PQCLEAN_REPORT.md`).

## What it needs from the build

| Requirement | Why |
|---|---|
| **Stack:** ML-DSA-44 keygen 37.4 KB, sign 43.8 KB; ML-DSA-87 sign 105.3 KB | pqm4 keeps all of its state on the stack (measured by stack painting) |
| **pqm4's own `mupq/common/fips202.c`** with `common/keccakf1600.S` | PQClean's `fips202.c` allocates the SHA-3 state on the heap and needs a free that pqm4's code does not call |
| **8-byte-aligned ML-KEM twiddle tables** (`ntt.c`) | the assembly loads them with doubleword accesses |

## How the M33 reports a stack shortage

With the SDK's default 32 KB stack (`STACK_SIZE =
DEFINED(__stack_size__)?__stack_size__:0x8000`), ML-DSA-44 key generation needs
more than is available. A custom `HardFault_Handler` capturing the ARMv8-M fault
status registers records:

```
PQM4_BEGIN alg=MLDSA level=44
kp..
=== HardFault ===
CFSR  = 0x00100000   HFSR  = 0x40000000
MMFAR = 0xE000ED34   BFAR  = 0xE000ED38     <- stale, never updated
stacked PC = 0x40000000  stacked LR = 0xE000ED34
[FORCED] escalated to HardFault
```

**Decode (ARMv8-M, Cortex-M33):**

- **CFSR bit 20 = STKOF**, stack overflow. On ARMv8-M the UsageFault status
  register places STKOF at UFSR bit 4, which is CFSR bit 20 (0x00100000). On
  ARMv7-M the same bit position means something else (the stack faults sit in
  the MemManage and BusFault fields there: MSTKERR bit 4, MUNSTKERR bit 3;
  STKERR bit 12, UNSTKERR bit 13), so the decode must use the ARMv8-M layout.
- **HFSR bit 30 = FORCED**: the UsageFault escalated to HardFault.
- The stacked PC and LR are not code addresses and MMFAR/BFAR are stale, as
  expected when the fault is raised by the stack-limit check itself.

## Why it matters

The M33's stack-limit register (MSPLIM) stops a stack overrun at the
instruction that causes it. An M4F (ARMv7-M) has no stack-limit hardware, so the
same shortage would silently overwrite whatever lies below the stack. On ARMv8-M
a stack budget that is too small shows up as a precise, diagnosable fault, which
makes porting stack-hungry PQC code to the M33 safer, not harder. The stack
budget for pqm4 (above) should be planned before integration: ML-DSA-87 signing
alone needs a third of the MCXN947's RAM.

## Files

- `../main.c` — `HardFault_Handler` (CFSR/HFSR/MMFAR/BFAR capture)
- `mldsa44_fault.txt` — raw fault-register capture (32 KB stack)
- `codebase/projects/pqc_matrix_mcxn947/` — the working build, all sizes
