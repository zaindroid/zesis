/* pqlib.c - run the TLS 1.3 handshake's ML-KEM and ML-DSA on PQClean or pqm4.
 *
 * wolfSSL's crypto callbacks (WOLF_CRYPTO_CB) hand every public-key operation
 * of a key with a device id to a registered callback. Three devices:
 *
 *   PQLIB_DEV_PASS    returns CRYPTOCB_UNAVAILABLE for everything, so wolfSSL
 *                     runs its own code: measures the cost of the dispatch
 *   PQLIB_DEV_PQCLEAN ML-KEM keygen/encaps/decaps and ML-DSA sign/verify on
 *                     PQClean (clean C)
 *   PQLIB_DEV_PQM4    the same on pqm4 (ML-KEM m4fspeed, ML-DSA m4f), the
 *                     renamed objects from ../pqc_matrix_mcxn947/pqm4_blobs
 *
 * Everything else (SHA-256, HKDF, AES-GCM, X25519, ECDSA, certificate
 * parsing, the TLS state machine) stays wolfSSL for all of them.
 *
 * wolfSSL keeps keys as its own objects, so the adapter converts at the
 * boundary: after keygen the PQClean/pqm4 secret key is decoded into the
 * MlKemKey (the TLS code encodes the public key from it), encapsulation
 * encodes the peer's public key from the MlKemKey, and decapsulation uses the
 * secret-key bytes kept from keygen. ML-DSA keys are exported raw (a copy).
 * The time spent in this glue is reported separately (adapter overhead).
 *
 * Stack: PQClean's ML-DSA-87 signing needs ~122 KB of stack, wolfSSL's needs
 * ~120 KB of heap instead. So that the firmware keeps the same memory layout
 * for every back end (184 KB pool, 48 KB stack, as in the other TLS builds),
 * each PQClean/pqm4 call runs on a stack borrowed from the pool: allocated
 * before the call, switched to (with MSPLIM moved), freed after. The pool's
 * peak therefore counts PQClean/pqm4 stack the way it counts wolfSSL heap.
 */
#include <stdint.h>
#include <string.h>

#include "wolfssl/wolfcrypt/settings.h"
#include "wolfssl/wolfcrypt/cryptocb.h"
#include "wolfssl/wolfcrypt/wc_mlkem.h"
#include "wolfssl/wolfcrypt/wc_mldsa.h"
#include "wolfssl/wolfcrypt/error-crypt.h"
#include "dwt.h"
#include "fsl_device_registers.h"
#include "pqlib.h"

#include "crypto_kem/ml-kem-512/clean/api.h"
#include "crypto_kem/ml-kem-768/clean/api.h"
#include "crypto_kem/ml-kem-1024/clean/api.h"
#include "crypto_sign/ml-dsa-44/clean/api.h"
#include "crypto_sign/ml-dsa-65/clean/api.h"
#include "crypto_sign/ml-dsa-87/clean/api.h"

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
PQM4_KEM(512) PQM4_KEM(768) PQM4_KEM(1024)
PQM4_DSA(44) PQM4_DSA(65) PQM4_DSA(87)

typedef struct {
    int (*kp)(uint8_t *, uint8_t *);
    int (*enc)(uint8_t *, uint8_t *, const uint8_t *);
    int (*dec)(uint8_t *, const uint8_t *, const uint8_t *);
    word32 pk, sk, ct;
} kem_fn;
typedef struct {
    int (*sign)(uint8_t *, size_t *, const uint8_t *, size_t, const uint8_t *, size_t, const uint8_t *);
    int (*verify)(const uint8_t *, size_t, const uint8_t *, size_t, const uint8_t *, size_t, const uint8_t *);
    word32 pk, sk, sig;
} dsa_fn;

/* [backend 0 = PQClean, 1 = pqm4][level 0..2] */
static const kem_fn KEM[2][3] = {
    {{PQCLEAN_MLKEM512_CLEAN_crypto_kem_keypair,  PQCLEAN_MLKEM512_CLEAN_crypto_kem_enc,  PQCLEAN_MLKEM512_CLEAN_crypto_kem_dec,   800, 1632,  768},
     {PQCLEAN_MLKEM768_CLEAN_crypto_kem_keypair,  PQCLEAN_MLKEM768_CLEAN_crypto_kem_enc,  PQCLEAN_MLKEM768_CLEAN_crypto_kem_dec,  1184, 2400, 1088},
     {PQCLEAN_MLKEM1024_CLEAN_crypto_kem_keypair, PQCLEAN_MLKEM1024_CLEAN_crypto_kem_enc, PQCLEAN_MLKEM1024_CLEAN_crypto_kem_dec, 1568, 3168, 1568}},
    {{pqm4_mlkem512_crypto_kem_keypair,  pqm4_mlkem512_crypto_kem_enc,  pqm4_mlkem512_crypto_kem_dec,   800, 1632,  768},
     {pqm4_mlkem768_crypto_kem_keypair,  pqm4_mlkem768_crypto_kem_enc,  pqm4_mlkem768_crypto_kem_dec,  1184, 2400, 1088},
     {pqm4_mlkem1024_crypto_kem_keypair, pqm4_mlkem1024_crypto_kem_enc, pqm4_mlkem1024_crypto_kem_dec, 1568, 3168, 1568}},
};
static const dsa_fn DSA[2][3] = {
    {{PQCLEAN_MLDSA44_CLEAN_crypto_sign_signature_ctx, PQCLEAN_MLDSA44_CLEAN_crypto_sign_verify_ctx, 1312, 2560, 2420},
     {PQCLEAN_MLDSA65_CLEAN_crypto_sign_signature_ctx, PQCLEAN_MLDSA65_CLEAN_crypto_sign_verify_ctx, 1952, 4032, 3309},
     {PQCLEAN_MLDSA87_CLEAN_crypto_sign_signature_ctx, PQCLEAN_MLDSA87_CLEAN_crypto_sign_verify_ctx, 2592, 4896, 4627}},
    {{pqm4_mldsa44_crypto_sign_signature_ctx, pqm4_mldsa44_crypto_sign_verify_ctx, 1312, 2560, 2420},
     {pqm4_mldsa65_crypto_sign_signature_ctx, pqm4_mldsa65_crypto_sign_verify_ctx, 1952, 4032, 3309},
     {pqm4_mldsa87_crypto_sign_signature_ctx, pqm4_mldsa87_crypto_sign_verify_ctx, 2592, 4896, 4627}},
};

pqlib_stats_t pqlib_stats;

/* Secret-key bytes from keygen, kept for decapsulation (one client key
 * share per handshake, so two slots are plenty). */
static struct { const void *key; uint8_t sk[3168]; } s_slot[2];
static uint8_t s_pk[2592], s_sk[4896];

void pqlib_reset(void)
{
    memset(&pqlib_stats, 0, sizeof pqlib_stats);
    s_slot[0].key = s_slot[1].key = NULL;
}

static int kem_level(MlKemKey *key)
{
    word32 l = 0;
    int r = wc_MlKemKey_PrivateKeySize(key, &l);
    pqlib_stats.last_lv = r ? r : (int)l;
    if (r != 0) return -1;
    return l == 1632 ? 0 : l == 2400 ? 1 : l == 3168 ? 2 : -1;
}
static int dsa_level(wc_MlDsaKey *key)
{
    byte p = 0;
    if (wc_MlDsaKey_GetParams(key, &p) != 0) return -1;
    return p == WC_ML_DSA_44 ? 0 : p == WC_ML_DSA_65 ? 1 : p == WC_ML_DSA_87 ? 2 : -1;
}

/* ------------------------------------------------------ borrowed stacks */
void *wolf_pqc_malloc(size_t n);
void  wolf_pqc_free(void *p);

typedef struct {
    int kind;                 /* 0 kp, 1 enc, 2 dec, 3 sign, 4 verify */
    const void *f;
    void *a[7];
    size_t n[3];
    int rc;
} call_t;

static void Thunk(void *p)
{
    call_t *c = (call_t *)p;
    switch (c->kind) {
    case 0: c->rc = ((int (*)(uint8_t *, uint8_t *))c->f)(c->a[0], c->a[1]); break;
    case 1: c->rc = ((int (*)(uint8_t *, uint8_t *, const uint8_t *))c->f)(c->a[0], c->a[1], c->a[2]); break;
    case 2: c->rc = ((int (*)(uint8_t *, const uint8_t *, const uint8_t *))c->f)(c->a[0], c->a[1], c->a[2]); break;
    case 3: c->rc = ((int (*)(uint8_t *, size_t *, const uint8_t *, size_t, const uint8_t *, size_t, const uint8_t *))c->f)
                    (c->a[0], (size_t *)c->a[1], c->a[2], c->n[0], c->a[3], c->n[1], c->a[4]); break;
    default: c->rc = ((int (*)(const uint8_t *, size_t, const uint8_t *, size_t, const uint8_t *, size_t, const uint8_t *))c->f)
                    (c->a[0], c->n[0], c->a[1], c->n[1], c->a[2], c->n[2], c->a[3]); break;
    }
}

/* Call fn(arg) with SP = top (8-byte aligned). */
__attribute__((naked, noinline)) static void OnStack(void (*fn)(void *), void *arg, void *top)
{
    __asm volatile(
        "mov   r3, sp        \n"
        "mov   sp, r2        \n"
        "push  {r3, lr}      \n"
        "mov   r12, r0       \n"
        "mov   r0, r1        \n"
        "blx   r12           \n"
        "pop   {r3, lr}      \n"
        "mov   sp, r3        \n"
        "bx    lr            \n");
}

/* Stack to borrow per call: the matrix measurement (pqc_matrix_mcxn947) of
 * the larger of PQClean and pqm4, plus 2 KB. */
static size_t StackFor(int kind, int lv)
{
    static const uint32_t kem[3] = {12u, 17u, 23u};        /* KB, all three ops */
    static const uint32_t sign[3] = {53u, 80u, 122u};
    static const uint32_t ver[3] = {38u, 59u, 93u};
    uint32_t kb = kind <= 2 ? kem[lv] : kind == 3 ? sign[lv] : ver[lv];
    return (size_t)(kb + 2u) * 1024u;
}

static int Run(call_t *c, int lv)
{
    size_t sz = StackFor(c->kind, lv);
    uint8_t *blk = (uint8_t *)wolf_pqc_malloc(sz);
    if (blk == NULL) return MEMORY_E;
    uint32_t lim = __get_MSPLIM();
    __set_MSPLIM((uint32_t)(uintptr_t)blk);
    uint32_t t = dwt_get();
    OnStack(Thunk, c, (void *)(((uintptr_t)blk + sz) & ~(uintptr_t)7u));
    pqlib_stats.lib_cyc += dwt_get() - t;
    __set_MSPLIM(lim);
    wolf_pqc_free(blk);
    return c->rc;
}

#define LIB_KP(lv, F, pk, sk)        do { call_t c_ = {0, (const void *)(F), {(pk), (sk)}, {0}, 0}; rc = Run(&c_, lv); } while (0)
#define LIB_ENC(lv, F, ct, ss, pk)   do { call_t c_ = {1, (const void *)(F), {(ct), (ss), (void *)(pk)}, {0}, 0}; rc = Run(&c_, lv); } while (0)
#define LIB_DEC(lv, F, ss, ct, sk)   do { call_t c_ = {2, (const void *)(F), {(ss), (void *)(ct), (void *)(sk)}, {0}, 0}; rc = Run(&c_, lv); } while (0)

static int Dispatch(int b, wc_CryptoInfo *info)
{
    int rc = CRYPTOCB_UNAVAILABLE;
    if (info->algo_type != WC_ALGO_TYPE_PK) return CRYPTOCB_UNAVAILABLE;

    switch (info->pk.type) {
    case WC_PK_TYPE_PQC_KEM_KEYGEN: {
        if (info->pk.pqc_kem_kg.type != WC_PQC_KEM_TYPE_MLKEM) break;
        MlKemKey *key = (MlKemKey *)info->pk.pqc_kem_kg.key;
        int lv = kem_level(key);
        if (lv < 0) break;
        const kem_fn *f = &KEM[b][lv];
        pqlib_stats.n[PQ_KG]++;
        LIB_KP(lv, f->kp, s_pk, s_sk);
        if (rc == 0) rc = wc_MlKemKey_DecodePrivateKey(key, s_sk, f->sk);
        if (rc == 0) {
            int sl = (s_slot[0].key == NULL || s_slot[0].key == key) ? 0 : 1;
            s_slot[sl].key = key;
            memcpy(s_slot[sl].sk, s_sk, f->sk);
        }
        break;
    }
    case WC_PK_TYPE_PQC_KEM_ENCAPS: {
        if (info->pk.pqc_encaps.type != WC_PQC_KEM_TYPE_MLKEM) break;
        MlKemKey *key = (MlKemKey *)info->pk.pqc_encaps.key;
        int lv = kem_level(key);
        if (lv < 0) break;
        const kem_fn *f = &KEM[b][lv];
        if (info->pk.pqc_encaps.ciphertextLen < f->ct || info->pk.pqc_encaps.sharedSecretLen < 32)
            return BUFFER_E;
        pqlib_stats.n[PQ_ENC]++;
        rc = wc_MlKemKey_EncodePublicKey(key, s_pk, f->pk);
        if (rc == 0) LIB_ENC(lv, f->enc, info->pk.pqc_encaps.ciphertext, info->pk.pqc_encaps.sharedSecret, s_pk);
        break;
    }
    case WC_PK_TYPE_PQC_KEM_DECAPS: {
        if (info->pk.pqc_decaps.type != WC_PQC_KEM_TYPE_MLKEM) break;
        MlKemKey *key = (MlKemKey *)info->pk.pqc_decaps.key;
        int lv = kem_level(key);
        if (lv < 0) break;
        const kem_fn *f = &KEM[b][lv];
        if (info->pk.pqc_decaps.ciphertextLen != f->ct || info->pk.pqc_decaps.sharedSecretLen < 32)
            return BAD_FUNC_ARG;
        pqlib_stats.n[PQ_DEC]++;
        const uint8_t *sk = NULL;
        for (int i = 0; i < 2; i++) if (s_slot[i].key == key) sk = s_slot[i].sk;
        if (sk == NULL) {                       /* key not from our keygen */
            rc = wc_MlKemKey_EncodePrivateKey(key, s_sk, f->sk);
            if (rc) break;
            sk = s_sk;
        }
        LIB_DEC(lv, f->dec, info->pk.pqc_decaps.sharedSecret, info->pk.pqc_decaps.ciphertext, sk);
        break;
    }
    case WC_PK_TYPE_PQC_SIG_SIGN: {
        if (info->pk.pqc_sign.type != WC_PQC_SIG_TYPE_MLDSA ||
            info->pk.pqc_sign.preHashType != WC_HASH_TYPE_NONE) break;
        wc_MlDsaKey *key = (wc_MlDsaKey *)info->pk.pqc_sign.key;
        int lv = dsa_level(key);
        if (lv < 0) break;
        const dsa_fn *f = &DSA[b][lv];
        if (*info->pk.pqc_sign.outlen < f->sig) return BUFFER_E;
        word32 l = f->sk;
        pqlib_stats.n[PQ_SIGN]++;
        rc = wc_MlDsaKey_ExportPrivRaw(key, s_sk, &l);
        if (rc == 0) {
            size_t sl = 0;
            call_t c_ = {3, (const void *)f->sign,
                         {info->pk.pqc_sign.out, &sl, (void *)info->pk.pqc_sign.in,
                          (void *)info->pk.pqc_sign.context, s_sk},
                         {info->pk.pqc_sign.inlen, info->pk.pqc_sign.contextLen}, 0};
            rc = Run(&c_, lv);
            *info->pk.pqc_sign.outlen = (word32)sl;
        }
        break;
    }
    case WC_PK_TYPE_PQC_SIG_VERIFY: {
        if (info->pk.pqc_verify.type != WC_PQC_SIG_TYPE_MLDSA ||
            info->pk.pqc_verify.preHashType != WC_HASH_TYPE_NONE) break;
        wc_MlDsaKey *key = (wc_MlDsaKey *)info->pk.pqc_verify.key;
        int lv = dsa_level(key);
        if (lv < 0) break;
        const dsa_fn *f = &DSA[b][lv];
        word32 l = f->pk;
        pqlib_stats.n[PQ_VERIFY]++;
        rc = wc_MlDsaKey_ExportPubRaw(key, s_pk, &l);
        if (rc == 0) {
            call_t c_ = {4, (const void *)f->verify,
                         {(void *)info->pk.pqc_verify.sig, (void *)info->pk.pqc_verify.msg,
                          (void *)info->pk.pqc_verify.context, s_pk},
                         {info->pk.pqc_verify.siglen, info->pk.pqc_verify.msglen,
                          info->pk.pqc_verify.contextLen}, 0};
            int v = Run(&c_, lv);
            if (v == MEMORY_E) { rc = v; break; }
            *info->pk.pqc_verify.res = (v == 0) ? 1 : 0;
            rc = 0;                             /* verify result goes in res */
        }
        break;
    }
    default:
        break;
    }
    return rc;
}

static int Callback(int devId, wc_CryptoInfo *info, void *ctx)
{
    (void)ctx;
    uint32_t t = dwt_get();
    int rc;
    if (devId == PQLIB_DEV_PASS) {
        if (info->algo_type == WC_ALGO_TYPE_PK) pqlib_stats.n[PQ_PASS]++;
        rc = CRYPTOCB_UNAVAILABLE;
    } else {
        rc = Dispatch(devId == PQLIB_DEV_PQCLEAN ? 0 : 1, info);
    }
    if (info->algo_type == WC_ALGO_TYPE_PK) {
        pqlib_stats.last_type = info->pk.type;
        pqlib_stats.last_sub = info->pk.type == WC_PK_TYPE_PQC_KEM_KEYGEN ? info->pk.pqc_kem_kg.type :
                               info->pk.type == WC_PK_TYPE_PQC_SIG_SIGN ? info->pk.pqc_sign.type : -1;
        pqlib_stats.last_rc = rc;
    }
    pqlib_stats.cb_cyc += dwt_get() - t;
    return rc;
}

int pqlib_init(void)
{
    int rc = wc_CryptoCb_RegisterDevice(PQLIB_DEV_PASS, Callback, NULL);
    if (rc == 0) rc = wc_CryptoCb_RegisterDevice(PQLIB_DEV_PQCLEAN, Callback, NULL);
    if (rc == 0) rc = wc_CryptoCb_RegisterDevice(PQLIB_DEV_PQM4, Callback, NULL);
    return rc;
}

/* PQClean and pqm4 randomness (ML-KEM keygen/encaps, ML-DSA hedged signing):
 * the same deterministic generator as the operation matrix. Benchmark only. */
static uint32_t s_rb = 0x9E3779B9u;
int PQCLEAN_randombytes(uint8_t *out, size_t n)
{
    for (size_t i = 0; i < n; i++) {
        s_rb ^= s_rb << 13; s_rb ^= s_rb >> 17; s_rb ^= s_rb << 5;
        out[i] = (uint8_t)s_rb;
    }
    return 0;
}
