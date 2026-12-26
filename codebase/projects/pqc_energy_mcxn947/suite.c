/* Energy suite firmware: every operation under test in one image, one burst
 * each, so a single PPK2 capture covers the whole comparison.
 *
 * Each burst repeats one operation until BURST_S seconds have passed (checked
 * on the cycle counter after every op), then prints how many ops it did and
 * the exact cycle count. Cycle per operation:
 *
 *     12 MHz gap (GAP_S)  ->  150 MHz busy-wait 0.5 s (baseline)
 *     ->  burst (D0 high)  ->  status line  ->  untimed setup of the next op
 *     ->  back to 12 MHz
 *
 * The 12 MHz gap draws ~2.5 mA against >=13 mA at 150 MHz, so the analysis
 * finds each active block from the current alone; the burst then starts
 * exactly BASELINE_S after the block starts and lasts the printed cycles.
 *
 * Serial lines (115200 8N1 on the MCU-Link VCOM):
 *   S,boot,core_hz=...,n_ops=...
 *   S,op,<cycle>,<idx>,<name>,ops=<n>,cycles=<c>,rc=<first nonzero rc>,chk=<hex>
 *   S,end,<cycle>
 *
 * Libraries: wolfSSL 5.9.2 (native wc_*) for ML-KEM-768, ML-DSA-44/65/87 and
 * ECC P-256; PQClean clean C for ML-KEM-768. Both with the deterministic RNGs
 * the rest of the benchmarks use.
 */
#include <stdint.h>
#include <string.h>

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
#include "wolfssl/wolfcrypt/random.h"
#include "api.h"

#define TRIGGER_GPIO  GPIO0
#define TRIGGER_PIN   29U
#define BURST_S       2u
#define BASELINE_S_X10 5u      /* 0.5 s */
#define GAP_S         1u

/* ------------------------------------------------------------------ trigger */
static void TriggerInit(void)
{
    port_pin_config_t muxCfg = {
        .pullSelect = kPORT_PullDisable,
        .slewRate = kPORT_FastSlewRate,
        .passiveFilterEnable = kPORT_PassiveFilterDisable,
        .openDrainEnable = kPORT_OpenDrainDisable,
        .driveStrength = kPORT_LowDriveStrength,
        .mux = kPORT_MuxAsGpio,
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

/* ------------------------------------------------------------- shared state */
static WC_RNG s_rng;
static uint32_t s_chk;              /* folds output bytes so nothing is optimised away */

static void Fold(const uint8_t *p, unsigned n)
{
    for (unsigned i = 0; i < n; i++) s_chk = (s_chk * 31u) ^ p[i];
}

/* ML-KEM-768 buffers (sizes from FIPS 203) */
static uint8_t k_pk[1184], k_sk[2400], k_ct[1088], k_ss[32];
static MlKemKey k_key;               /* persistent wolfSSL key for enc/dec */

/* ML-DSA buffers, sized for level 87 */
static uint8_t d_sig[4627];
static uint8_t d_msg[32];
static wc_MlDsaKey d_key;            /* persistent key for sign/verify */
static int d_level_ready;            /* level d_key currently holds, 0 = none */
static word32 d_siglen;

/* ECC P-256 */
static ecc_key e_a, e_b;             /* persistent pair for ECDH / ECDSA */
static uint8_t e_hash[32], e_sig[80], e_ss[32];
static word32 e_siglen;

/* ------------------------------------------------------------ the operations
 * Each returns 0 on success. Setup that is not part of the measured operation
 * (persistent keys, a ciphertext to decapsulate, a signature to verify) runs
 * in the op's prepare() before the burst starts. */

static int w_kem_prep(void)
{
    static int ready;
    if (ready) wc_MlKemKey_Free(&k_key);
    ready = 1;
    int rc = wc_MlKemKey_Init(&k_key, WC_ML_KEM_768, NULL, INVALID_DEVID);
    if (rc == 0) rc = wc_MlKemKey_MakeKey(&k_key, &s_rng);
    if (rc == 0) rc = wc_MlKemKey_Encapsulate(&k_key, k_ct, k_ss, &s_rng);
    return rc;
}
static int w_kem_kp(void)
{
    MlKemKey key;
    int rc = wc_MlKemKey_Init(&key, WC_ML_KEM_768, NULL, INVALID_DEVID);
    if (rc == 0) rc = wc_MlKemKey_MakeKey(&key, &s_rng);
    wc_MlKemKey_Free(&key);
    return rc;
}
static int w_kem_enc(void)
{
    int rc = wc_MlKemKey_Encapsulate(&k_key, k_ct, k_ss, &s_rng);
    Fold(k_ss, 4);
    return rc;
}
static int w_kem_dec(void)
{
    int rc = wc_MlKemKey_Decapsulate(&k_key, k_ss, k_ct, sizeof k_ct);
    Fold(k_ss, 4);
    return rc;
}

static int p_kem_prep(void)
{
    int rc = PQCLEAN_MLKEM768_CLEAN_crypto_kem_keypair(k_pk, k_sk);
    if (rc == 0) rc = PQCLEAN_MLKEM768_CLEAN_crypto_kem_enc(k_ct, k_ss, k_pk);
    return rc;
}
static int p_kem_kp(void)  { int rc = PQCLEAN_MLKEM768_CLEAN_crypto_kem_keypair(k_pk, k_sk); Fold(k_pk, 4); return rc; }
static int p_kem_enc(void) { int rc = PQCLEAN_MLKEM768_CLEAN_crypto_kem_enc(k_ct, k_ss, k_pk); Fold(k_ss, 4); return rc; }
static int p_kem_dec(void) { int rc = PQCLEAN_MLKEM768_CLEAN_crypto_kem_dec(k_ss, k_ct, k_sk); Fold(k_ss, 4); return rc; }

static int dsa_level_of(int lvl) { return lvl == 44 ? WC_ML_DSA_44 : lvl == 65 ? WC_ML_DSA_65 : WC_ML_DSA_87; }

static int dsa_prep(int lvl)
{
    if (d_level_ready) { wc_MlDsaKey_Free(&d_key); d_level_ready = 0; }
    int rc = wc_MlDsaKey_Init(&d_key, NULL, INVALID_DEVID);
    if (rc == 0) rc = wc_MlDsaKey_SetParams(&d_key, dsa_level_of(lvl));
    if (rc == 0) rc = wc_MlDsaKey_MakeKey(&d_key, &s_rng);
    for (unsigned i = 0; i < sizeof d_msg; i++) d_msg[i] = (uint8_t)(i * 7u + 1u);
    if (rc == 0) {
        d_siglen = sizeof d_sig;
        rc = wc_MlDsaKey_SignCtx(&d_key, NULL, 0, d_sig, &d_siglen, d_msg, sizeof d_msg, &s_rng);
    }
    if (rc == 0) d_level_ready = lvl;
    return rc;
}
static int dsa44_prep(void) { return dsa_prep(44); }
static int dsa65_prep(void) { return dsa_prep(65); }
static int dsa87_prep(void) { return dsa_prep(87); }

static int dsa_kp(int lvl)
{
    wc_MlDsaKey key;
    int rc = wc_MlDsaKey_Init(&key, NULL, INVALID_DEVID);
    if (rc == 0) rc = wc_MlDsaKey_SetParams(&key, dsa_level_of(lvl));
    if (rc == 0) rc = wc_MlDsaKey_MakeKey(&key, &s_rng);
    wc_MlDsaKey_Free(&key);
    return rc;
}
static int dsa44_kp(void) { return dsa_kp(44); }
static int dsa65_kp(void) { return dsa_kp(65); }
static int dsa87_kp(void) { return dsa_kp(87); }

static int dsa_sign(void)
{
    word32 sl = sizeof d_sig;
    d_msg[0]++;                                   /* new message each time */
    int rc = wc_MlDsaKey_SignCtx(&d_key, NULL, 0, d_sig, &sl, d_msg, sizeof d_msg, &s_rng);
    d_siglen = sl;
    Fold(d_sig, 4);
    return rc;
}
static int dsa_verify(void)
{
    int res = 0;
    int rc = wc_MlDsaKey_VerifyCtx(&d_key, d_sig, d_siglen, NULL, 0, d_msg, sizeof d_msg, &res);
    if (rc == 0 && res != 1) rc = -9999;          /* a valid signature must verify */
    return rc;
}

static int ecc_prep(void)
{
    static int ready;
    if (ready) { wc_ecc_free(&e_a); wc_ecc_free(&e_b); }
    int rc = wc_ecc_init(&e_a);
    if (rc == 0) rc = wc_ecc_init(&e_b);
    if (rc == 0) rc = wc_ecc_make_key_ex(&s_rng, 32, &e_a, ECC_SECP256R1);
    if (rc == 0) rc = wc_ecc_make_key_ex(&s_rng, 32, &e_b, ECC_SECP256R1);
    if (rc == 0) rc = wc_ecc_set_rng(&e_a, &s_rng);   /* ECC_TIMING_RESISTANT needs it for ECDH */
    for (unsigned i = 0; i < sizeof e_hash; i++) e_hash[i] = (uint8_t)(0xA5u ^ i);
    if (rc == 0) {
        e_siglen = sizeof e_sig;
        rc = wc_ecc_sign_hash(e_hash, sizeof e_hash, e_sig, &e_siglen, &s_rng, &e_a);
    }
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
static int ecc_ecdh(void)
{
    word32 l = sizeof e_ss;
    int rc = wc_ecc_shared_secret(&e_a, &e_b, e_ss, &l);
    Fold(e_ss, 4);
    return rc;
}
static int ecc_sign(void)
{
    word32 l = sizeof e_sig;
    e_hash[0]++;
    int rc = wc_ecc_sign_hash(e_hash, sizeof e_hash, e_sig, &l, &s_rng, &e_a);
    e_siglen = l;
    Fold(e_sig, 4);
    return rc;
}
static int ecc_verify(void)
{
    int res = 0;
    int rc = wc_ecc_verify_hash(e_sig, e_siglen, e_hash, sizeof e_hash, &res, &e_a);
    if (rc == 0 && res != 1) rc = -9999;
    return rc;
}

typedef struct {
    const char *name;
    int (*prep)(void);        /* untimed setup before the burst, may be NULL */
    int (*op)(void);
} op_t;

static const op_t s_ops[] = {
    {"wolf_mlkem768_keypair", NULL,        w_kem_kp},
    {"wolf_mlkem768_encaps",  w_kem_prep,  w_kem_enc},
    {"wolf_mlkem768_decaps",  NULL,        w_kem_dec},
    {"pqclean_mlkem768_keypair", NULL,     p_kem_kp},
    {"pqclean_mlkem768_encaps",  p_kem_prep, p_kem_enc},
    {"pqclean_mlkem768_decaps",  NULL,     p_kem_dec},
    {"wolf_mldsa44_keygen",   NULL,        dsa44_kp},
    {"wolf_mldsa44_sign",     dsa44_prep,  dsa_sign},
    {"wolf_mldsa44_verify",   NULL,        dsa_verify},
    {"wolf_mldsa65_keygen",   NULL,        dsa65_kp},
    {"wolf_mldsa65_sign",     dsa65_prep,  dsa_sign},
    {"wolf_mldsa65_verify",   NULL,        dsa_verify},
    {"wolf_mldsa87_keygen",   NULL,        dsa87_kp},
    {"wolf_mldsa87_sign",     dsa87_prep,  dsa_sign},
    {"wolf_mldsa87_verify",   NULL,        dsa_verify},
    {"wolf_p256_keygen",      NULL,        ecc_kp},
    {"wolf_p256_ecdh",        ecc_prep,    ecc_ecdh},
    {"wolf_p256_ecdsa_sign",  NULL,        ecc_sign},
    {"wolf_p256_ecdsa_verify", NULL,       ecc_verify},
};
#define N_OPS ((int)(sizeof s_ops / sizeof s_ops[0]))

int main(void)
{
    BOARD_InitHardware();
    dwt_init();
    TriggerInit();
    TrigLow();
    int rc = wc_InitRng(&s_rng);

    PRINTF("\r\nS,boot,core_hz=%u,n_ops=%d,burst_s=%u,rng_rc=%d\r\n",
           (unsigned)SystemCoreClock, N_OPS, BURST_S, rc);

    /* Setup for op i runs right after op i-1's status line, still at 150 MHz,
       and before the 12 MHz gap. Each 150 MHz block is then exactly
       baseline -> burst -> status -> next setup, so the burst always starts
       BASELINE after the block starts. */
    int next_rc = s_ops[0].prep ? s_ops[0].prep() : 0;

    for (uint32_t cycle = 1;; cycle++) {
        for (int i = 0; i < N_OPS; i++) {
            const op_t *o = &s_ops[i];
            int first_rc = next_rc;

            DelayCycles(SystemCoreClock / 10u * BASELINE_S_X10);   /* baseline */

            uint32_t budget = SystemCoreClock * BURST_S;
            uint32_t n = 0;
            s_chk = 0;
            dwt_reset();
            TrigHigh();
            do {
                int r = o->op();
                if (r != 0 && first_rc == 0) first_rc = r;
                n++;
            } while (dwt_get() < budget);
            TrigLow();
            uint32_t cyc = dwt_get();

            PRINTF("S,op,%u,%d,%s,ops=%u,cycles=%u,rc=%d,chk=%08x\r\n",
                   (unsigned)cycle, i, o->name, (unsigned)n, (unsigned)cyc,
                   first_rc, (unsigned)s_chk);
            DelayCycles(SystemCoreClock / 50u);                    /* UART drain */

            const op_t *nx = &s_ops[(i + 1) % N_OPS];
            next_rc = nx->prep ? nx->prep() : 0;

            BOARD_BootClockFRO12M();
            DelayCycles(SystemCoreClock * GAP_S);                  /* low gap */
            BOARD_BootClockPLL150M();
        }
        PRINTF("S,end,%u\r\n", (unsigned)cycle);
    }
}
