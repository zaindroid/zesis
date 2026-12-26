/* user_settings.h — wolfSSL TLS 1.3 + PQC for the FRDM-MCXN947 (Cortex-M33,
 * bare metal).
 *
 * Reproducibility: the feature set is wolfSSL's own upstream reference
 * configuration examples/configs/user_settings_pq.h, included unchanged from
 * the wolfSSL tree (codebase/wolfssl, 5.9.2, commit 0ee11c71ac). This file
 * adds only what a bare-metal board needs to run it; every addition is
 * listed below and none of them changes which TLS or crypto algorithms are
 * built.
 *
 * Library and firmware must both be compiled with -DWOLFSSL_USER_SETTINGS and
 * with this directory and <wolfssl>/examples/configs on the include path.
 */
#ifndef TLS13_MCXN947_USER_SETTINGS_H
#define TLS13_MCXN947_USER_SETTINGS_H

/* ---- 1. upstream feature set, unchanged ------------------------------- */
#include "user_settings_pq.h"

/* ---- 2. bare-metal platform overlay ------------------------------------ */
#define SINGLE_THREADED        /* no RTOS */
#define NO_FILESYSTEM          /* certs/keys come from C arrays (*_buffer APIs) */
#define WOLFSSL_NO_SOCK        /* no BSD sockets ...                          */
#define WOLFSSL_USER_IO        /* ... the firmware installs in-memory I/O     */
#define NO_WRITEV              /* ssl.h would otherwise include <sys/uio.h>   */
#define WOLFSSL_SMALL_STACK    /* large temporaries on the heap, not stack    */

/* Default: C code only, the same choice as the SecureMark-V2 harness build,
 * so the numbers stay comparable with it.
 * Experiment switch TLS13_ASM=1: wolfSSL's Thumb-2 assembly, with the macro
 * set of examples/configs/user_settings_embedded.h for Cortex-M (AES, GCM,
 * SHA-256/512, SHA-3, ML-KEM, Curve25519 as inline asm) plus the Cortex-M SP
 * assembly for P-256 (WOLFSSL_SP_ARM_CORTEX_M_ASM, sp_cortexm.c). */
#if defined(TLS13_ASM) && TLS13_ASM
    #define WOLFSSL_ARMASM
    #define WOLFSSL_ARMASM_THUMB2
    #define WOLFSSL_ARMASM_INLINE
    #define WOLFSSL_ARMASM_NO_NEON
    #define WOLFSSL_ARMASM_NO_HW_CRYPTO
    #define WOLFSSL_ARM_ARCH 7
    #define WOLFSSL_SP_ARM_CORTEX_M_ASM
#else
    #define WOLFSSL_NO_ASM
#endif

/* No real-time clock on the board: certificate validity dates are not
 * checked (the wolfSSL test certificates' dates do not matter here). The
 * TLS 1.3 session-ticket clock is supplied by the firmware from the DWT
 * cycle counter (USER_TICKS -> LowResTimer / TimeNowInMilliseconds). */
#define NO_ASN_TIME
#define USER_TICKS

/* Hybrid TLS 1.3 groups (X25519MLKEM768, SecP256r1MLKEM768, SecP384r1MLKEM1024).
 * wolfSSL's ./configure defines this by default (configure.ac, ENABLED_PQC_HYBRIDS=yes);
 * user_settings_pq.h does not, so set it here to match a default configure build. */
#ifndef WOLFSSL_PQC_HYBRIDS
    #define WOLFSSL_PQC_HYBRIDS
#endif

/* Variant switch (the only algorithm-side difference between the two builds):
 *   default        : math exactly as user_settings_pq.h (generic SP-math ECC)
 *   TLS13_SP_ECC=1 : + WOLFSSL_HAVE_SP_ECC, the optimised P-256 code that the
 *                    SecureMark-V2 harness library and the energy suite use. */
#if defined(TLS13_SP_ECC) && TLS13_SP_ECC
    #define WOLFSSL_HAVE_SP_ECC
    #define TLS13_MATH_NAME "pq_ref+sp_ecc"
#else
    #define TLS13_MATH_NAME "pq_ref"
#endif

/* Experiment switch TLS13_NO_SHA512=1: build without SHA-384/SHA-512. wolfSSL
 * feeds the handshake transcript to every hash it is built with (HashRaw() in
 * src/internal.c), so with SHA-384 and SHA-512 enabled every handshake byte is
 * hashed three times although TLS_AES_128_GCM_SHA256 needs SHA-256 only. This
 * also removes the TLS_AES_256_GCM_SHA384 suite. */
#if defined(TLS13_NO_SHA512) && TLS13_NO_SHA512
    #undef WOLFSSL_SHA384
    #undef WOLFSSL_SHA512
#endif

/* Switch TLS13_CRYPTO_CB=1: crypto callbacks, so the firmware can hand
 * ML-KEM and ML-DSA to PQClean or pqm4 inside the same handshake
 * (wc_CryptoCb_RegisterDevice + wolfSSL_CTX_SetDevId). Keys of a session
 * without a device id (INVALID_DEVID) still use wolfSSL's own code. */
#if defined(TLS13_CRYPTO_CB) && TLS13_CRYPTO_CB
    #define WOLF_CRYPTO_CB
#endif

/* Pin the struct layout. wolfSSL turns anonymous unions on only for C11 and
 * later; the library is compiled as C17 but the MCUXpresso firmware as gnu99,
 * so without this the two disagree on wc_CryptoInfo (cryptocb.h) and a
 * callback reads the wrong fields. GCC accepts anonymous unions in gnu99. */
#define HAVE_ANONYMOUS_INLINE_AGGREGATES 1

/* Heap: every XMALLOC/XFREE/XREALLOC goes to the firmware's static pool,
 * which also records the high-water mark (peak heap per handshake). */
#include <stddef.h>
#define XMALLOC_OVERRIDE
void *wolf_pqc_malloc(size_t n);
void  wolf_pqc_free(void *p);
void *wolf_pqc_realloc(void *p, size_t n);
#define XMALLOC(s, h, t)     wolf_pqc_malloc((s))
#define XFREE(p, h, t)       wolf_pqc_free((p))
#define XREALLOC(p, n, h, t) wolf_pqc_realloc((p), (n))

/* Entropy: upstream keeps the Hash-DRBG (HAVE_HASHDRBG); only its seed comes
 * from the firmware. For the benchmark the seed is deterministic, so runs are
 * repeatable. NOT a secure configuration; replace with the MCXN947 TRNG for
 * anything beyond measurement. */
int tls13_bench_seed(unsigned char *out, unsigned int sz);
#define CUSTOM_RAND_GENERATE_SEED  tls13_bench_seed

#endif /* TLS13_MCXN947_USER_SETTINGS_H */
