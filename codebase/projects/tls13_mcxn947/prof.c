#ifndef TLS13_PROF
#define TLS13_PROF 0
#endif
#if TLS13_PROF
/* prof.c - handshake profiler for tls13_mcxn947 (built only with TLS13_PROF=1).
 *
 * Each function below is wrapped with the linker (-Wl,--wrap=<fn>): calls from
 * one wolfSSL object file into another go to __wrap_<fn>, which times the real
 * function with the DWT cycle counter. wolfSSL itself is not modified. Calls
 * inside the same object file are not wrapped (they do not go through the
 * linker), so for example ML-DSA's internal SHAKE calls stay inside ML-DSA.
 *
 * Times are inclusive (a wrapped function that calls another wrapped function
 * is counted in both); prof_top[] adds up only the outermost wrapped calls, so
 * handshake time minus prof_top is the part no wrapped function covers.
 * prof_side selects the client (0) or server (1) bucket; -1 disables counting.
 */
#include <stdint.h>
#include <stddef.h>
#include "dwt.h"
#include "prof.h"

#include <wolfssl/wolfcrypt/settings.h>
#include <wolfssl/wolfcrypt/types.h>
#include <wolfssl/wolfcrypt/wc_mldsa.h>
#include <wolfssl/wolfcrypt/wc_mlkem.h>
#include <wolfssl/wolfcrypt/asn.h>
#include <wolfssl/wolfcrypt/sha256.h>
#include <wolfssl/wolfcrypt/hmac.h>
#include <wolfssl/wolfcrypt/aes.h>
#include <wolfssl/wolfcrypt/ecc.h>
#include <wolfssl/wolfcrypt/curve25519.h>

void *__real_memcpy(void *d, const void *s, size_t n);
void *__real_memset(void *d, int c, size_t n);
void *__real_memmove(void *d, const void *s, size_t n);
volatile int prof_side = -1;
prof_ent_t prof_tab[2][PROF_N];
uint32_t prof_top[2];
static int s_depth;

const char *const prof_name[PROF_N] = {
#define X(id, name) name,
    PROF_LIST
#undef X
};

void prof_clear(void)
{
    for (int s = 0; s < 2; s++) {
        prof_top[s] = 0;
        for (int i = 0; i < PROF_N; i++) prof_tab[s][i].cyc = prof_tab[s][i].calls = 0;
    }
}

uint32_t prof_enter(void)
{
    s_depth++;
    return dwt_get();
}

void prof_leave(int id, uint32_t t0)
{
    uint32_t d = dwt_get() - t0;
    s_depth--;
    if (prof_side < 0) return;
    prof_tab[prof_side][id].cyc += d;
    prof_tab[prof_side][id].calls++;
    if (s_depth == 0) prof_top[prof_side] += d;
}

/* allocator time: called from pool_alloc.c, not counted in prof_top (it is
 * mostly nested inside the wrapped functions) */
void prof_alloc(int id, uint32_t d)
{
    if (prof_side < 0) return;
    prof_tab[prof_side][id].cyc += d;
    prof_tab[prof_side][id].calls++;
}

#define WRAP(id, ret, fn, params, args)                    \
    ret __real_##fn params;                                \
    ret __wrap_##fn params                                 \
    {                                                      \
        uint32_t t0 = prof_enter();                        \
        ret r = __real_##fn args;                          \
        prof_leave(id, t0);                                \
        return r;                                          \
    }

WRAP(P_MLDSA_SIGN, int, wc_MlDsaKey_SignCtx,
     (wc_MlDsaKey* key, const byte* ctx, byte ctxLen, byte* sig, word32* sigLen,
      const byte* msg, word32 msgLen, WC_RNG* rng),
     (key, ctx, ctxLen, sig, sigLen, msg, msgLen, rng))
WRAP(P_MLDSA_VERIFYCTX, int, wc_MlDsaKey_VerifyCtx,
     (wc_MlDsaKey* key, const byte* sig, word32 sigLen, const byte* ctx, byte ctxLen,
      const byte* msg, word32 msgLen, int* res),
     (key, sig, sigLen, ctx, ctxLen, msg, msgLen, res))
WRAP(P_MLDSA_VERIFY, int, wc_MlDsaKey_Verify,
     (wc_MlDsaKey* key, const byte* sig, word32 sigLen, const byte* msg, word32 msgLen,
      int* res),
     (key, sig, sigLen, msg, msgLen, res))
WRAP(P_MLDSA_PRIVDEC, int, wc_MlDsaKey_PrivateKeyDecode,
     (wc_MlDsaKey* key, const byte* input, word32 inSz, word32* inOutIdx),
     (key, input, inSz, inOutIdx))
WRAP(P_MLDSA_PUBDEC, int, wc_MlDsaKey_PublicKeyDecode,
     (wc_MlDsaKey* key, const byte* input, word32 inSz, word32* inOutIdx),
     (key, input, inSz, inOutIdx))

WRAP(P_MLKEM_MAKEKEY, int, wc_MlKemKey_MakeKey, (MlKemKey* key, WC_RNG* rng), (key, rng))
WRAP(P_MLKEM_ENCAPS, int, wc_MlKemKey_Encapsulate,
     (MlKemKey* key, unsigned char* ct, unsigned char* ss, WC_RNG* rng), (key, ct, ss, rng))
WRAP(P_MLKEM_DECAPS, int, wc_MlKemKey_Decapsulate,
     (MlKemKey* key, unsigned char* ss, const unsigned char* ct, word32 len), (key, ss, ct, len))
WRAP(P_MLKEM_DECPRIV, int, wc_MlKemKey_DecodePrivateKey,
     (MlKemKey* key, const unsigned char* in, word32 len), (key, in, len))
WRAP(P_MLKEM_DECPUB, int, wc_MlKemKey_DecodePublicKey,
     (MlKemKey* key, const unsigned char* in, word32 len), (key, in, len))
WRAP(P_MLKEM_ENCPRIV, int, wc_MlKemKey_EncodePrivateKey,
     (MlKemKey* key, unsigned char* out, word32 len), (key, out, len))
WRAP(P_MLKEM_ENCPUB, int, wc_MlKemKey_EncodePublicKey,
     (MlKemKey* key, unsigned char* out, word32 len), (key, out, len))

WRAP(P_PARSECERT, int, ParseCertRelative,
     (DecodedCert* cert, int type, int verify, void* cm, Signer* extraCa),
     (cert, type, verify, cm, extraCa))

WRAP(P_X25519_MAKE, int, wc_curve25519_make_key,
     (WC_RNG* rng, int keysize, curve25519_key* key), (rng, keysize, key))
WRAP(P_X25519_SHARED, int, wc_curve25519_shared_secret_ex,
     (curve25519_key* private_key, curve25519_key* public_key, byte* out, word32* outlen,
      int endian),
     (private_key, public_key, out, outlen, endian))
WRAP(P_ECC_MAKE, int, wc_ecc_make_key_ex,
     (WC_RNG* rng, int keysize, ecc_key* key, int curve_id), (rng, keysize, key, curve_id))
WRAP(P_ECC_SHARED, int, wc_ecc_shared_secret,
     (ecc_key* private_key, ecc_key* public_key, byte* out, word32* outlen),
     (private_key, public_key, out, outlen))
WRAP(P_ECC_SIGN, int, wc_ecc_sign_hash,
     (const byte* in, word32 inlen, byte* out, word32* outlen, WC_RNG* rng, ecc_key* key),
     (in, inlen, out, outlen, rng, key))
WRAP(P_ECC_VERIFY, int, wc_ecc_verify_hash,
     (const byte* sig, word32 siglen, const byte* hash, word32 hashlen, int* res, ecc_key* key),
     (sig, siglen, hash, hashlen, res, key))

WRAP(P_SHA256_UPD, int, wc_Sha256Update, (wc_Sha256* sha, const byte* data, word32 len),
     (sha, data, len))
WRAP(P_SHA256_FIN, int, wc_Sha256Final, (wc_Sha256* sha, byte* hash), (sha, hash))
WRAP(P_HMAC_UPD, int, wc_HmacUpdate, (Hmac* hmac, const byte* msg, word32 length),
     (hmac, msg, length))
WRAP(P_GCM_ENC, int, wc_AesGcmEncrypt,
     (Aes* aes, byte* out, const byte* in, word32 sz, const byte* iv, word32 ivSz,
      byte* authTag, word32 authTagSz, const byte* authIn, word32 authInSz),
     (aes, out, in, sz, iv, ivSz, authTag, authTagSz, authIn, authInSz))
WRAP(P_GCM_DEC, int, wc_AesGcmDecrypt,
     (Aes* aes, byte* out, const byte* in, word32 sz, const byte* iv, word32 ivSz,
      const byte* authTag, word32 authTagSz, const byte* authIn, word32 authInSz),
     (aes, out, in, sz, iv, ivSz, authTag, authTagSz, authIn, authInSz))
WRAP(P_GCM_ENC_EX, int, wc_AesGcmEncrypt_ex,
     (Aes* aes, byte* out, const byte* in, word32 sz, byte* ivOut, word32 ivOutSz,
      byte* authTag, word32 authTagSz, const byte* authIn, word32 authInSz),
     (aes, out, in, sz, ivOut, ivOutSz, authTag, authTagSz, authIn, authInSz))
/* ---- PC sampling: SysTick at PROF_HZ records the interrupted PC into
 * 64-byte buckets of the code range, one table per side. */
#include "fsl_device_registers.h"
#ifndef PROF_HZ
#define PROF_HZ 20000u
#endif
#define PC_SHIFT 6
#define PC_BUCKETS ((0x50000u >> PC_SHIFT))
uint16_t prof_pc[2][PC_BUCKETS];
uint32_t prof_pc_other[2];
volatile int prof_sampling;

void prof_tick(uint32_t *frame)
{
    int s = prof_side;
    if (!prof_sampling || s < 0) return;
    uint32_t pc = frame[6] & ~1u;
    if (pc < 0x50000u) {
        uint16_t *b = &prof_pc[s][pc >> PC_SHIFT];
        if (*b != 0xFFFFu) (*b)++;
    } else {
        prof_pc_other[s]++;
    }
}

__attribute__((naked)) void SysTick_Handler(void)
{
    __asm volatile("tst lr, #4\n"
                   "ite eq\n"
                   "mrseq r0, msp\n"
                   "mrsne r0, psp\n"
                   "b prof_tick\n");
}

void prof_pc_start(void)
{
    __real_memset(prof_pc, 0, sizeof(prof_pc));
    prof_pc_other[0] = prof_pc_other[1] = 0;
    SysTick_Config(SystemCoreClock / PROF_HZ);
    prof_sampling = 1;
}

void prof_pc_stop(void)
{
    prof_sampling = 0;
    SysTick->CTRL = 0;
}

/* bulk copies and clears; counted but kept out of prof_top like the allocator */
void *__wrap_memcpy(void *d, const void *s, size_t n)
{ uint32_t t = dwt_get(); void *r = __real_memcpy(d, s, n); prof_alloc(P_MEMCPY, dwt_get() - t); return r; }
void *__wrap_memset(void *d, int c, size_t n)
{ uint32_t t = dwt_get(); void *r = __real_memset(d, c, n); prof_alloc(P_MEMSET, dwt_get() - t); return r; }
void *__wrap_memmove(void *d, const void *s, size_t n)
{ uint32_t t = dwt_get(); void *r = __real_memmove(d, s, n); prof_alloc(P_MEMMOVE, dwt_get() - t); return r; }
#endif
