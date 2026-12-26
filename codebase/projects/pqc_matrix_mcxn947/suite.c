/* PQC operation matrix on the FRDM-MCXN947 (Cortex-M33, 150 MHz).
 *
 * Every ML-KEM size (512/768/1024: keypair, encaps, decaps) and every ML-DSA
 * level (44/65/87: keygen, sign, verify) for three libraries, plus the
 * classical baselines (X25519, P-256 ECDH/ECDSA), in one image:
 *
 *   wolfSSL 5.9.2  - the same libwolfssl_tls13.a the TLS 1.3 benchmark links
 *                    (MATRIX_WOLF_ASM=0: C build with SP ECC;
 *                     MATRIX_WOLF_ASM=1: Thumb-2 assembly build)
 *   PQClean        - clean C reference code            (MATRIX_SET=0 only)
 *   pqm4           - Cortex-M4 assembly (ML-KEM m4fspeed, ML-DSA m4f),
 *                    linked as renamed objects from build_pqm4_blobs.sh
 *                                                       (MATRIX_SET=0 only)
 *
 * Each operation runs as one burst (repeated until BURST_S seconds pass),
 * framed for the PPK2 exactly like pqc_energy_mcxn947/suite.c:
 *   12 MHz gap -> 150 MHz baseline 0.5 s -> burst (D0 high) -> status line
 *   -> untimed setup of the next op -> back to 12 MHz.
 * Inside the burst every single operation is timed with the DWT counter, so
 * the status line also carries min / max / standard deviation per op. Stack
 * use is measured by painting the free stack before the burst; heap use is
 * the wolfSSL pool high-water mark.
 *
 * At boot a cross-library check runs for every size: keys, ciphertexts and
 * signatures made by one library must be accepted by the others. That shows
 * all builds (including the wolfSSL assembly build) compute FIPS 203/204, not
 * just something self-consistent.
 *
 * Serial (115200 8N1, MCU-Link VCOM):
 *   M,boot,core_hz=..,n_ops=..,wolf_asm=..,set=..
 *   M,xcheck,<what>,rc=<0 ok>
 *   M,op,<round>,<idx>,<name>,ops=..,cycles=..,min=..,max=..,sd=..,stack=..,heap=..,rc=..,chk=..
 *   M,end,<round>
 */
#include <stdint.h>
#include <string.h>
#include <stdio.h>

#include "fsl_debug_console.h"
#include "fsl_gpio.h"
#include "fsl_port.h"
#include "board.h"
#include "app.h"
#include "clock_config.h"
#include "dwt.h"

#include "wolfssl/wolfcrypt/settings.h"
#include "wolfssl/wolfcrypt/wc_mlkem.h"
#include "wolfssl/wolfcrypt/wc_mldsa.h"
#include "wolfssl/wolfcrypt/ecc.h"
#include "wolfssl/wolfcrypt/curve25519.h"
#include "wolfssl/wolfcrypt/random.h"

#include "crypto_kem/ml-kem-512/clean/api.h"
#include "crypto_kem/ml-kem-768/clean/api.h"
#include "crypto_kem/ml-kem-1024/clean/api.h"
#include "crypto_sign/ml-dsa-44/clean/api.h"
#include "crypto_sign/ml-dsa-65/clean/api.h"
#include "crypto_sign/ml-dsa-87/clean/api.h"

#ifndef MATRIX_SET
#define MATRIX_SET 0          /* 0 = all three libraries, 1 = wolfSSL only */
#endif
#ifndef MATRIX_WOLF_ASM
#define MATRIX_WOLF_ASM 0
#endif

#define TRIGGER_GPIO  GPIO0
#define TRIGGER_PIN   29U
#define BURST_S       2u
#define BASELINE_S_X10 5u
#define GAP_S         1u

size_t pool_used(void);
size_t pool_peak(void);
void   pool_reset_peak(void);

/* ---------------------------------------------------------------- pqm4 API */
#define PQM4_KEM(l) \
    int pqm4_mlkem##l##_crypto_kem_keypair(uint8_t *, uint8_t *); \
    int pqm4_mlkem##l##_crypto_kem_enc(uint8_t *, uint8_t *, const uint8_t *); \
    int pqm4_mlkem##l##_crypto_kem_dec(uint8_t *, const uint8_t *, const uint8_t *);
#define PQM4_DSA(l) \
    int pqm4_mldsa##l##_crypto_sign_keypair(uint8_t *, uint8_t *); \
    int pqm4_mldsa##l##_crypto_sign_signature_ctx(uint8_t *, size_t *, const uint8_t *, size_t, \
                                                  const uint8_t *, size_t, const uint8_t *); \
    int pqm4_mldsa##l##_crypto_sign_verify_ctx(const uint8_t *, size_t, const uint8_t *, size_t, \
                                               const uint8_t *, size_t, const uint8_t *);
#if MATRIX_SET == 0
PQM4_KEM(512) PQM4_KEM(768) PQM4_KEM(1024)
PQM4_DSA(44) PQM4_DSA(65) PQM4_DSA(87)
#endif

/* ------------------------------------------------------------------ trigger */
static void TriggerInit(void)
{
    port_pin_config_t muxCfg = {
        .pullSelect = kPORT_PullDisable, .slewRate = kPORT_FastSlewRate,
        .passiveFilterEnable = kPORT_PassiveFilterDisable,
        .openDrainEnable = kPORT_OpenDrainDisable,
        .driveStrength = kPORT_LowDriveStrength, .mux = kPORT_MuxAsGpio,
    };
    CLOCK_EnableClock(kCLOCK_Port0);
    PORT_SetPinConfig(PORT0, TRIGGER_PIN, &muxCfg);
    gpio_pin_config_t cfg = {kGPIO_DigitalOutput, 0};
    GPIO_PinInit(TRIGGER_GPIO, TRIGGER_PIN, &cfg);
}
static inline void TrigHigh(void) { GPIO_PinWrite(TRIGGER_GPIO, TRIGGER_PIN, 1); }
static inline void TrigLow(void)  { GPIO_PinWrite(TRIGGER_GPIO, TRIGGER_PIN, 0); }
static void DelayCycles(uint32_t n)
{
    uint32_t start = dwt_get();
    while ((uint32_t)(dwt_get() - start) < n) { }
}

/* ---------------------------------------------------------- randomness
 * PQClean and pqm4 call PQCLEAN_randombytes: a fast deterministic generator
 * (benchmark only, not secure). wolfSSL uses its own Hash-DRBG with a fixed
 * seed (pool_alloc.c), as in the TLS benchmark. */
static uint32_t s_rb = 0x9E3779B9u;
static const uint8_t *s_rb_fixed;      /* diagnostics: return these bytes instead */
int PQCLEAN_randombytes(uint8_t *out, size_t n)
{
    if (s_rb_fixed) { memcpy(out, s_rb_fixed, n); return 0; }
    for (size_t i = 0; i < n; i++) {
        s_rb ^= s_rb << 13; s_rb ^= s_rb >> 17; s_rb ^= s_rb << 5;
        out[i] = (uint8_t)s_rb;
    }
    return 0;
}

static WC_RNG s_rng;
static uint32_t s_chk;
static void Fold(const uint8_t *p, unsigned n) { for (unsigned i = 0; i < n; i++) s_chk = (s_chk * 31u) ^ p[i]; }

/* Buffers sized for the largest parameter sets. */
static uint8_t b_pk[2592], b_sk[4896], b_ct[1568], b_ss[32], b_ss_ref[32];
static uint8_t b_sig[4627], b_msg[32];
static size_t  b_siglen;

/* -------------------------------------------------------- scheme interface */
typedef struct {
    int (*kp)(uint8_t *pk, uint8_t *sk);
    int (*enc)(uint8_t *ct, uint8_t *ss, const uint8_t *pk);
    int (*dec)(uint8_t *ss, const uint8_t *ct, const uint8_t *sk);
    int wtype;                                  /* wolfSSL type (WC_ML_KEM_512 is 0) */
    unsigned pk, sk, ct;
    int is_wolf;
} kem_t;
typedef struct {
    int (*kp)(uint8_t *pk, uint8_t *sk);
    int (*sign)(uint8_t *sig, size_t *siglen, const uint8_t *m, size_t mlen,
                const uint8_t *ctx, size_t ctxlen, const uint8_t *sk);
    int (*verify)(const uint8_t *sig, size_t siglen, const uint8_t *m, size_t mlen,
                  const uint8_t *ctx, size_t ctxlen, const uint8_t *pk);
    int wlevel;                                 /* wolfSSL level */
    unsigned pk, sk, sig;
    int is_wolf;
} dsa_t;

static const kem_t *g_kem;
static const dsa_t *g_dsa;
static int g_keep;                 /* wolf keypair adapters: keep the key object */

/* ---- wolfSSL adapters. The keypair op encodes pk and sk to bytes, like
 * PQClean/pqm4 output them; enc/dec use the key object the keypair made
 * (prepared before the burst), as wolfSSL's TLS code does. */
static MlKemKey w_kem;  static int w_kem_ready;
static int wk_kp(uint8_t *pk, uint8_t *sk)
{
    MlKemKey tmp, *k = g_keep ? &w_kem : &tmp;
    if (g_keep && w_kem_ready) { wc_MlKemKey_Free(&w_kem); w_kem_ready = 0; }
    int rc = wc_MlKemKey_Init(k, g_kem->wtype, NULL, INVALID_DEVID);
    if (rc == 0) rc = wc_MlKemKey_MakeKey(k, &s_rng);
    if (rc == 0) rc = wc_MlKemKey_EncodePublicKey(k, pk, g_kem->pk);
    if (rc == 0) rc = wc_MlKemKey_EncodePrivateKey(k, sk, g_kem->sk);
    if (g_keep) w_kem_ready = 1; else wc_MlKemKey_Free(k);
    return rc;
}
static int wk_enc(uint8_t *ct, uint8_t *ss, const uint8_t *pk)
{ (void)pk; return wc_MlKemKey_Encapsulate(&w_kem, ct, ss, &s_rng); }
static int wk_dec(uint8_t *ss, const uint8_t *ct, const uint8_t *sk)
{ (void)sk; return wc_MlKemKey_Decapsulate(&w_kem, ss, ct, g_kem->ct); }

static wc_MlDsaKey w_dsa; static int w_dsa_ready;
static int wd_kp(uint8_t *pk, uint8_t *sk)
{
    wc_MlDsaKey tmp, *k = g_keep ? &w_dsa : &tmp;
    if (g_keep && w_dsa_ready) { wc_MlDsaKey_Free(&w_dsa); w_dsa_ready = 0; }
    int rc = wc_MlDsaKey_Init(k, NULL, INVALID_DEVID);
    if (rc == 0) rc = wc_MlDsaKey_SetParams(k, g_dsa->wlevel);
    if (rc == 0) rc = wc_MlDsaKey_MakeKey(k, &s_rng);
    word32 l = g_dsa->pk;
    if (rc == 0) rc = wc_MlDsaKey_ExportPubRaw(k, pk, &l);
    l = g_dsa->sk;
    if (rc == 0) rc = wc_MlDsaKey_ExportPrivRaw(k, sk, &l);
    if (g_keep) w_dsa_ready = 1; else wc_MlDsaKey_Free(k);
    return rc;
}
static int wd_sign(uint8_t *sig, size_t *siglen, const uint8_t *m, size_t mlen,
                   const uint8_t *ctx, size_t ctxlen, const uint8_t *sk)
{
    (void)sk;
    word32 l = (word32)*siglen;
    int rc = wc_MlDsaKey_SignCtx(&w_dsa, ctx, (byte)ctxlen, sig, &l, m, (word32)mlen, &s_rng);
    *siglen = l;
    return rc;
}
static int wd_verify(const uint8_t *sig, size_t siglen, const uint8_t *m, size_t mlen,
                     const uint8_t *ctx, size_t ctxlen, const uint8_t *pk)
{
    (void)pk;
    int res = 0;
    int rc = wc_MlDsaKey_VerifyCtx(&w_dsa, sig, (word32)siglen, ctx, (byte)ctxlen, m, (word32)mlen, &res);
    return rc ? rc : (res == 1 ? 0 : -1);
}

static const kem_t W_KEM[3] = {
    {wk_kp, wk_enc, wk_dec, WC_ML_KEM_512,   800, 1632,  768, 1},
    {wk_kp, wk_enc, wk_dec, WC_ML_KEM_768,  1184, 2400, 1088, 1},
    {wk_kp, wk_enc, wk_dec, WC_ML_KEM_1024, 1568, 3168, 1568, 1},
};
static const dsa_t W_DSA[3] = {
    {wd_kp, wd_sign, wd_verify, WC_ML_DSA_44, 1312, 2560, 2420, 1},
    {wd_kp, wd_sign, wd_verify, WC_ML_DSA_65, 1952, 4032, 3309, 1},
    {wd_kp, wd_sign, wd_verify, WC_ML_DSA_87, 2592, 4896, 4627, 1},
};
static const kem_t P_KEM[3] = {
    {PQCLEAN_MLKEM512_CLEAN_crypto_kem_keypair,  PQCLEAN_MLKEM512_CLEAN_crypto_kem_enc,  PQCLEAN_MLKEM512_CLEAN_crypto_kem_dec,  0,  800, 1632,  768},
    {PQCLEAN_MLKEM768_CLEAN_crypto_kem_keypair,  PQCLEAN_MLKEM768_CLEAN_crypto_kem_enc,  PQCLEAN_MLKEM768_CLEAN_crypto_kem_dec,  0, 1184, 2400, 1088},
    {PQCLEAN_MLKEM1024_CLEAN_crypto_kem_keypair, PQCLEAN_MLKEM1024_CLEAN_crypto_kem_enc, PQCLEAN_MLKEM1024_CLEAN_crypto_kem_dec, 0, 1568, 3168, 1568},
};
static const dsa_t P_DSA[3] = {
    {PQCLEAN_MLDSA44_CLEAN_crypto_sign_keypair, PQCLEAN_MLDSA44_CLEAN_crypto_sign_signature_ctx, PQCLEAN_MLDSA44_CLEAN_crypto_sign_verify_ctx, 0, 1312, 2560, 2420},
    {PQCLEAN_MLDSA65_CLEAN_crypto_sign_keypair, PQCLEAN_MLDSA65_CLEAN_crypto_sign_signature_ctx, PQCLEAN_MLDSA65_CLEAN_crypto_sign_verify_ctx, 0, 1952, 4032, 3309},
    {PQCLEAN_MLDSA87_CLEAN_crypto_sign_keypair, PQCLEAN_MLDSA87_CLEAN_crypto_sign_signature_ctx, PQCLEAN_MLDSA87_CLEAN_crypto_sign_verify_ctx, 0, 2592, 4896, 4627},
};
#if MATRIX_SET == 0
static const kem_t M_KEM[3] = {
    {pqm4_mlkem512_crypto_kem_keypair,  pqm4_mlkem512_crypto_kem_enc,  pqm4_mlkem512_crypto_kem_dec,  0,  800, 1632,  768},
    {pqm4_mlkem768_crypto_kem_keypair,  pqm4_mlkem768_crypto_kem_enc,  pqm4_mlkem768_crypto_kem_dec,  0, 1184, 2400, 1088},
    {pqm4_mlkem1024_crypto_kem_keypair, pqm4_mlkem1024_crypto_kem_enc, pqm4_mlkem1024_crypto_kem_dec, 0, 1568, 3168, 1568},
};
static const dsa_t M_DSA[3] = {
    {pqm4_mldsa44_crypto_sign_keypair, pqm4_mldsa44_crypto_sign_signature_ctx, pqm4_mldsa44_crypto_sign_verify_ctx, 0, 1312, 2560, 2420},
    {pqm4_mldsa65_crypto_sign_keypair, pqm4_mldsa65_crypto_sign_signature_ctx, pqm4_mldsa65_crypto_sign_verify_ctx, 0, 1952, 4032, 3309},
    {pqm4_mldsa87_crypto_sign_keypair, pqm4_mldsa87_crypto_sign_signature_ctx, pqm4_mldsa87_crypto_sign_verify_ctx, 0, 2592, 4896, 4627},
};
#endif

/* -------------------------------------------------------- generic ops */
static int kem_prep_enc(void) { g_keep = 1; int rc = g_kem->kp(b_pk, b_sk); g_keep = 0; return rc; }
static int kem_prep_dec(void) { return g_kem->enc(b_ct, b_ss_ref, b_pk); }
static int kem_kp(void)  { int rc = g_kem->kp(b_pk, b_sk); Fold(b_pk, 4); return rc; }
static int kem_enc(void) { int rc = g_kem->enc(b_ct, b_ss, b_pk); Fold(b_ss, 4); return rc; }
static int kem_dec(void)
{
    int rc = g_kem->dec(b_ss, b_ct, b_sk);
    if (rc == 0 && memcmp(b_ss, b_ss_ref, 32) != 0) rc = -9998;   /* must match encaps */
    Fold(b_ss, 4);
    return rc;
}
/* After kem_kp's burst the key object no longer matches b_pk/b_sk, so the
 * encaps prep makes a fresh keypair (kept), and decaps reuses it. */

static int dsa_prep_sign(void)
{
    for (unsigned i = 0; i < sizeof b_msg; i++) b_msg[i] = (uint8_t)(i * 7u + 1u);
    g_keep = 1; int rc = g_dsa->kp(b_pk, b_sk); g_keep = 0;
    return rc;
}
static int dsa_prep_verify(void)
{
    b_siglen = g_dsa->sig;
    return g_dsa->sign(b_sig, &b_siglen, b_msg, sizeof b_msg, NULL, 0, b_sk);
}
static int dsa_kp(void) { int rc = g_dsa->kp(b_pk, b_sk); Fold(b_pk, 4); return rc; }
static int dsa_sign(void)
{
    size_t l = g_dsa->sig;
    b_msg[0]++;                                   /* new message every time */
    int rc = g_dsa->sign(b_sig, &l, b_msg, sizeof b_msg, NULL, 0, b_sk);
    Fold(b_sig, 4);
    return rc;
}
static int dsa_verify(void)
{
    return g_dsa->verify(b_sig, b_siglen, b_msg, sizeof b_msg, NULL, 0, b_pk);
}

/* ------------------------------------------------------------- classical */
static ecc_key e_a, e_b;
static uint8_t e_hash[32], e_sig[80], e_ss[32];
static word32 e_siglen;
static int ecc_prep(void)
{
    static int ready;
    if (ready) { wc_ecc_free(&e_a); wc_ecc_free(&e_b); }
    int rc = wc_ecc_init(&e_a);
    if (rc == 0) rc = wc_ecc_init(&e_b);
    if (rc == 0) rc = wc_ecc_make_key_ex(&s_rng, 32, &e_a, ECC_SECP256R1);
    if (rc == 0) rc = wc_ecc_make_key_ex(&s_rng, 32, &e_b, ECC_SECP256R1);
    if (rc == 0) rc = wc_ecc_set_rng(&e_a, &s_rng);
    for (unsigned i = 0; i < sizeof e_hash; i++) e_hash[i] = (uint8_t)(0xA5u ^ i);
    if (rc == 0) { e_siglen = sizeof e_sig; rc = wc_ecc_sign_hash(e_hash, 32, e_sig, &e_siglen, &s_rng, &e_a); }
    ready = 1;
    return rc;
}
static int ecc_kp(void)
{
    ecc_key k;
    int rc = wc_ecc_init(&k);
    if (rc == 0) rc = wc_ecc_make_key_ex(&s_rng, 32, &k, ECC_SECP256R1);
    wc_ecc_free(&k);
    return rc;
}
static int ecc_ecdh(void) { word32 l = 32; int rc = wc_ecc_shared_secret(&e_a, &e_b, e_ss, &l); Fold(e_ss, 4); return rc; }
static int ecc_sign(void)
{
    word32 l = sizeof e_sig; e_hash[0]++;
    int rc = wc_ecc_sign_hash(e_hash, 32, e_sig, &l, &s_rng, &e_a);
    e_siglen = l; Fold(e_sig, 4); return rc;
}
static int ecc_verify(void)
{
    int res = 0;
    int rc = wc_ecc_verify_hash(e_sig, e_siglen, e_hash, 32, &res, &e_a);
    return rc ? rc : (res == 1 ? 0 : -9999);
}
static curve25519_key x_a, x_b;
static int x_prep(void)
{
    static int ready;
    if (ready) { wc_curve25519_free(&x_a); wc_curve25519_free(&x_b); }
    int rc = wc_curve25519_init(&x_a);
    if (rc == 0) rc = wc_curve25519_init(&x_b);
    if (rc == 0) rc = wc_curve25519_make_key(&s_rng, 32, &x_a);
    if (rc == 0) rc = wc_curve25519_make_key(&s_rng, 32, &x_b);
    ready = 1;
    return rc;
}
static int x_kp(void)
{
    curve25519_key k;
    int rc = wc_curve25519_init(&k);
    if (rc == 0) rc = wc_curve25519_make_key(&s_rng, 32, &k);
    wc_curve25519_free(&k);
    return rc;
}
static int x_shared(void)
{
    word32 l = 32;
    int rc = wc_curve25519_shared_secret(&x_a, &x_b, e_ss, &l);
    Fold(e_ss, 4);
    return rc;
}

/* ------------------------------------------------------------ op table */
typedef struct {
    const char *name;
    const kem_t *kem;
    const dsa_t *dsa;
    int (*prep)(void);
    int (*op)(void);
} op_t;

#define KEM_OPS(lib, tbl, i, l) \
    {lib "_mlkem" #l "_keypair", &tbl[i], NULL, NULL,         kem_kp},  \
    {lib "_mlkem" #l "_encaps",  &tbl[i], NULL, kem_prep_enc, kem_enc}, \
    {lib "_mlkem" #l "_decaps",  &tbl[i], NULL, kem_prep_dec, kem_dec}
#define DSA_OPS(lib, tbl, i, l) \
    {lib "_mldsa" #l "_keygen", NULL, &tbl[i], NULL,            dsa_kp},   \
    {lib "_mldsa" #l "_sign",   NULL, &tbl[i], dsa_prep_sign,   dsa_sign}, \
    {lib "_mldsa" #l "_verify", NULL, &tbl[i], dsa_prep_verify, dsa_verify}

static const op_t s_ops[] = {
    KEM_OPS("wolf", W_KEM, 0, 512), KEM_OPS("wolf", W_KEM, 1, 768), KEM_OPS("wolf", W_KEM, 2, 1024),
    DSA_OPS("wolf", W_DSA, 0, 44),  DSA_OPS("wolf", W_DSA, 1, 65),  DSA_OPS("wolf", W_DSA, 2, 87),
#if MATRIX_SET == 0
    KEM_OPS("pqclean", P_KEM, 0, 512), KEM_OPS("pqclean", P_KEM, 1, 768), KEM_OPS("pqclean", P_KEM, 2, 1024),
    DSA_OPS("pqclean", P_DSA, 0, 44),  DSA_OPS("pqclean", P_DSA, 1, 65),  DSA_OPS("pqclean", P_DSA, 2, 87),
    KEM_OPS("pqm4", M_KEM, 0, 512), KEM_OPS("pqm4", M_KEM, 1, 768), KEM_OPS("pqm4", M_KEM, 2, 1024),
    DSA_OPS("pqm4", M_DSA, 0, 44),  DSA_OPS("pqm4", M_DSA, 1, 65),  DSA_OPS("pqm4", M_DSA, 2, 87),
#endif
    {"wolf_x25519_keygen",      NULL, NULL, NULL,     x_kp},
    {"wolf_x25519_shared",      NULL, NULL, x_prep,   x_shared},
    {"wolf_p256_keygen",        NULL, NULL, NULL,     ecc_kp},
    {"wolf_p256_ecdh",          NULL, NULL, ecc_prep, ecc_ecdh},
    {"wolf_p256_ecdsa_sign",    NULL, NULL, NULL,     ecc_sign},
    {"wolf_p256_ecdsa_verify",  NULL, NULL, NULL,     ecc_verify},
};
#define N_OPS ((int)(sizeof s_ops / sizeof s_ops[0]))

/* ------------------------------------------------------- cross-library check */
static int xc_kem(const kem_t *a, const kem_t *b)
{   /* a makes the keypair, b encapsulates, a decapsulates */
    uint8_t ss2[32];
    g_kem = a; g_keep = 1; int rc = a->kp(b_pk, b_sk); g_keep = 0;
    if (rc) return 1;
    if (b->is_wolf) {   /* wolfSSL as encapsulator: import the public key */
        MlKemKey k;
        rc = wc_MlKemKey_Init(&k, b->wtype, NULL, INVALID_DEVID);
        if (rc == 0) rc = wc_MlKemKey_DecodePublicKey(&k, b_pk, b->pk);
        if (rc == 0) rc = wc_MlKemKey_Encapsulate(&k, b_ct, b_ss_ref, &s_rng);
        wc_MlKemKey_Free(&k);
    } else rc = b->enc(b_ct, b_ss_ref, b_pk);
    if (rc) return 2;
    if (a->is_wolf) rc = wc_MlKemKey_Decapsulate(&w_kem, ss2, b_ct, a->ct);
    else rc = a->dec(ss2, b_ct, b_sk);
    if (rc) return 3;
    return memcmp(ss2, b_ss_ref, 32) ? 4 : 0;
}
static int xc_dsa(const dsa_t *a, const dsa_t *b)
{   /* a signs, b verifies */
    for (unsigned i = 0; i < sizeof b_msg; i++) b_msg[i] = (uint8_t)(i * 3u + 5u);
    g_dsa = a; g_keep = 1; int rc = a->kp(b_pk, b_sk); g_keep = 0;
    if (rc) return 1;
    b_siglen = a->sig;
    rc = a->sign(b_sig, &b_siglen, b_msg, sizeof b_msg, NULL, 0, b_sk);
    if (rc) return 2;
    if (b->is_wolf) {
        wc_MlDsaKey k; int res = 0;
        rc = wc_MlDsaKey_Init(&k, NULL, INVALID_DEVID);
        if (rc == 0) rc = wc_MlDsaKey_SetParams(&k, b->wlevel);
        if (rc == 0) rc = wc_MlDsaKey_ImportPubRaw(&k, b_pk, b->pk);
        if (rc == 0) rc = wc_MlDsaKey_VerifyCtx(&k, b_sig, (word32)b_siglen, NULL, 0, b_msg, sizeof b_msg, &res);
        wc_MlDsaKey_Free(&k);
        if (rc) return 3;
        return res == 1 ? 0 : 4;
    }
    rc = b->verify(b_sig, b_siglen, b_msg, sizeof b_msg, NULL, 0, b_pk);
    return rc ? 4 : 0;
}
/* Each pair is tried XC_N times with fresh keys and randomness; the line gives
 * the number of failures and the last nonzero code. */
#define XC_N 20
static void XcKem(const char *what, const kem_t *a, const kem_t *b)
{
    int bad = 0, last = 0;
    for (int r = 0; r < XC_N; r++) { int c = xc_kem(a, b); if (c) { bad++; last = c; } }
    PRINTF("M,xcheck,%s,fail=%d/%d,rc=%d\r\n", what, bad, XC_N, last);
}
static void XcDsa(const char *what, const dsa_t *a, const dsa_t *b)
{
    int bad = 0, last = 0;
    for (int r = 0; r < XC_N; r++) { int c = xc_dsa(a, b); if (c) { bad++; last = c; } }
    PRINTF("M,xcheck,%s,fail=%d/%d,rc=%d\r\n", what, bad, XC_N, last);
}
#ifdef MATRIX_DIAG512
/* Same message m into wolfSSL and PQClean ML-KEM encapsulation, compare. */
static void Diag(int idx, const kem_t *P, int wtype, unsigned pkl, unsigned ctl)
{
    static uint8_t ct2[1568], pk2[1568];
    uint8_t m[32], ss2[32], ss3[32];
    for (int r = 0; r < 3; r++) {
        for (int i = 0; i < 32; i++) m[i] = (uint8_t)(r * 13 + i);
        P->kp(b_pk, b_sk);
        MlKemKey k;
        int rc = wc_MlKemKey_Init(&k, wtype, NULL, INVALID_DEVID);
        if (rc == 0) rc = wc_MlKemKey_DecodePublicKey(&k, b_pk, pkl);
        int rc2 = wc_MlKemKey_EncodePublicKey(&k, pk2, pkl);
        int pkdiff = 0; for (unsigned i = 0; i < pkl; i++) pkdiff += pk2[i] != b_pk[i];
        if (rc == 0) rc = wc_MlKemKey_EncapsulateWithRandom(&k, b_ct, b_ss, m, 32);
        wc_MlKemKey_Free(&k);
        s_rb_fixed = m; P->enc(ct2, ss2, b_pk); s_rb_fixed = NULL;
        P->dec(ss3, b_ct, b_sk);
        int first = -1, nd = 0;
        for (unsigned i = 0; i < ctl; i++) if (b_ct[i] != ct2[i]) { if (first < 0) first = i; nd++; }
        PRINTF("M,diag,%d,try=%d,rc=%d,enc_rc=%d,pk_roundtrip_diff=%d,ct_first_diff=%d,ct_ndiff=%d,ss_eq_enc=%d,ss_eq_dec=%d\r\n",
               idx, r, rc, rc2, pkdiff, first, nd, !memcmp(b_ss, ss2, 32), !memcmp(b_ss, ss3, 32));
        /* same, but wolfSSL draws m from its DRBG */
        rc = wc_MlKemKey_Init(&k, wtype, NULL, INVALID_DEVID);
        if (rc == 0) rc = wc_MlKemKey_DecodePublicKey(&k, b_pk, pkl);
        if (rc == 0) rc = wc_MlKemKey_Encapsulate(&k, b_ct, b_ss, &s_rng);
        wc_MlKemKey_Free(&k);
        P->dec(ss3, b_ct, b_sk);
        PRINTF("M,diag,%d,try=%d,drbg_rc=%d,drbg_ss_eq_dec=%d\r\n", idx, r, rc, !memcmp(b_ss, ss3, 32));
    }
}
#endif
static void CrossCheck(void)
{
#ifdef MATRIX_DIAG512
    Diag(512, &P_KEM[0], WC_ML_KEM_512, 800, 768);
    Diag(768, &P_KEM[1], WC_ML_KEM_768, 1184, 1088);
#endif
    static const char *kn[3] = {"512", "768", "1024"}, *dn[3] = {"44", "65", "87"};
    char w[64];
    for (int i = 0; i < 3; i++) {
        snprintf(w, sizeof w, "mlkem%s_wolf_self", kn[i]);         XcKem(w, &W_KEM[i], &W_KEM[i]);
        snprintf(w, sizeof w, "mlkem%s_wolf_kp_pqclean_enc", kn[i]); XcKem(w, &W_KEM[i], &P_KEM[i]);
        snprintf(w, sizeof w, "mlkem%s_pqclean_kp_wolf_enc", kn[i]); XcKem(w, &P_KEM[i], &W_KEM[i]);
#if MATRIX_SET == 0
        snprintf(w, sizeof w, "mlkem%s_pqm4_kp_wolf_enc", kn[i]);    XcKem(w, &M_KEM[i], &W_KEM[i]);
        snprintf(w, sizeof w, "mlkem%s_wolf_kp_pqm4_enc", kn[i]);    XcKem(w, &W_KEM[i], &M_KEM[i]);
        snprintf(w, sizeof w, "mlkem%s_pqm4_kp_pqclean_enc", kn[i]); XcKem(w, &M_KEM[i], &P_KEM[i]);
        snprintf(w, sizeof w, "mlkem%s_pqclean_kp_pqm4_enc", kn[i]); XcKem(w, &P_KEM[i], &M_KEM[i]);
#endif
    }
    for (int i = 0; i < 3; i++) {
        snprintf(w, sizeof w, "mldsa%s_wolf_sign_pqclean_verify", dn[i]); XcDsa(w, &W_DSA[i], &P_DSA[i]);
        snprintf(w, sizeof w, "mldsa%s_pqclean_sign_wolf_verify", dn[i]); XcDsa(w, &P_DSA[i], &W_DSA[i]);
#if MATRIX_SET == 0
        snprintf(w, sizeof w, "mldsa%s_pqm4_sign_wolf_verify", dn[i]);    XcDsa(w, &M_DSA[i], &W_DSA[i]);
        snprintf(w, sizeof w, "mldsa%s_pqm4_sign_pqclean_verify", dn[i]); XcDsa(w, &M_DSA[i], &P_DSA[i]);
        snprintf(w, sizeof w, "mldsa%s_pqclean_sign_pqm4_verify", dn[i]); XcDsa(w, &P_DSA[i], &M_DSA[i]);
#endif
    }
}

/* ------------------------------------------------------------ stack paint */
extern uint32_t __StackLimit[];
#define PAINT 0xA5A5A5A5u
static uint32_t *s_paint_top;
static void StackPaint(void)
{
    uint32_t sp = __get_MSP();
    s_paint_top = (uint32_t *)((sp - 256u) & ~3u);
    for (uint32_t *p = __StackLimit + 16; p < s_paint_top; p++) *p = PAINT;
}
static uint32_t StackUsed(void)
{
    uint32_t *p = __StackLimit + 16;
    while (p < s_paint_top && *p == PAINT) p++;
    return (uint32_t)((uintptr_t)s_paint_top - (uintptr_t)p) + 256u;
}

/* ------------------------------------------------------------------- main */
static int Prep(const op_t *o)
{
    if (o->kem) g_kem = o->kem;
    if (o->dsa) g_dsa = o->dsa;
    return o->prep ? o->prep() : 0;
}

int main(void)
{
    BOARD_InitHardware();
    dwt_init();
    TriggerInit();
    TrigLow();
    int rc = wc_InitRng(&s_rng);
    PRINTF("\r\nM,boot,core_hz=%u,n_ops=%d,wolf_asm=%d,set=%d,burst_s=%u,rng_rc=%d\r\n",
           (unsigned)SystemCoreClock, N_OPS, MATRIX_WOLF_ASM, MATRIX_SET, BURST_S, rc);
    CrossCheck();

    int next_rc = Prep(&s_ops[0]);
    for (uint32_t round = 1;; round++) {
        for (int i = 0; i < N_OPS; i++) {
            const op_t *o = &s_ops[i];
            int first_rc = next_rc;
            if (o->kem) g_kem = o->kem;
            if (o->dsa) g_dsa = o->dsa;

            StackPaint();
            size_t heap0 = pool_used();
            pool_reset_peak();
            DelayCycles(SystemCoreClock / 10u * BASELINE_S_X10);     /* baseline */

            uint32_t budget = SystemCoreClock * BURST_S;
            uint32_t n = 0, mn = 0xFFFFFFFFu, mx = 0;
            uint64_t sum = 0, sq = 0;
            s_chk = 0;
            dwt_reset();
            TrigHigh();
            do {
                uint32_t t0 = dwt_get();
                int r = o->op();
                uint32_t d = dwt_get() - t0;
                if (r != 0 && first_rc == 0) first_rc = r;
                if (d < mn) mn = d;
                if (d > mx) mx = d;
                sum += d; sq += (uint64_t)d * d;
                n++;
            } while (dwt_get() < budget);
            TrigLow();
            uint32_t cyc = dwt_get();
            double mean = (double)sum / n, var = (double)sq / n - mean * mean;
            uint32_t sd = var > 0 ? (uint32_t)__builtin_sqrt(var) : 0;
            uint32_t stk = StackUsed();
            uint32_t heap = (uint32_t)(pool_peak() - heap0);

            PRINTF("M,op,%u,%d,%s,ops=%u,cycles=%u,min=%u,max=%u,sd=%u,stack=%u,heap=%u,rc=%d,chk=%08x\r\n",
                   (unsigned)round, i, o->name, (unsigned)n, (unsigned)cyc, (unsigned)mn,
                   (unsigned)mx, (unsigned)sd, (unsigned)stk, (unsigned)heap, first_rc,
                   (unsigned)s_chk);
            DelayCycles(SystemCoreClock / 50u);                       /* UART drain */

            next_rc = Prep(&s_ops[(i + 1) % N_OPS]);

            BOARD_BootClockFRO12M();
            DelayCycles(SystemCoreClock * GAP_S);                    /* low gap */
            BOARD_BootClockPLL150M();
        }
        PRINTF("M,end,%u\r\n", (unsigned)round);
    }
}
