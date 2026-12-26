/* TLS 1.3 handshake benchmark: client and server on one FRDM-MCXN947.
 *
 * Based on wolfSSL's own examples/tls13/tls13_memio.c (in-memory transport,
 * client and server WOLFSSL objects in one process, handshake driven by
 * alternating wolfSSL_connect / wolfSSL_accept). Added here:
 *   - each wolfSSL_connect / wolfSSL_accept call is timed with the DWT cycle
 *     counter, so client and server cost are reported separately;
 *   - bytes are counted in each direction (exact TLS record bytes on the wire);
 *   - peak heap (static pool high-water mark) and peak stack per configuration;
 *   - after every handshake one 64-byte application record goes each way, so a
 *     handshake only counts if the session really works;
 *   - a loop over key-exchange group x server certificate configurations.
 *
 * wolfSSL config: upstream examples/configs/user_settings_pq.h (unchanged) +
 * the bare-metal overlay in wolfssl-tls/user_settings.h. Cipher suite fixed to
 * TLS_AES_128_GCM_SHA256 for every configuration. The client verifies the
 * server certificate (one CA signature check) and the CertificateVerify; no
 * client authentication.
 *
 * Serial (115200 8N1, MCU-Link VCOM):
 *   T,boot,core_hz=..,wolfssl=..,math=..,n_cfg=..,reps=..
 *   T,ctx,<i>,<name>,rc=..,heap_after_ctx=..
 *   T,hs,<i>,<name>,<rep>,rc=..,err_c=..,err_s=..,cli_cyc=..,srv_cyc=..,
 *        c2s=..,s2c=..,c2s_rec=..,s2c_rec=..,iters=..,heap_peak=..,group=..,suite=..
 *   T,cfg,<i>,<name>,stack_peak=..
 *   T,end,<round>
 * D0 (P0_29) is high while the handshakes of one configuration run.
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
#ifndef TLS13_PROF
#define TLS13_PROF 0
#endif
#if TLS13_PROF
#include "prof.h"
#define PSIDE(x) (prof_side = (x))
#else
#define PSIDE(x) ((void)0)
#endif

#include <wolfssl/wolfcrypt/settings.h>
#include <wolfssl/ssl.h>
#include <wolfssl/version.h>
#define USE_CERT_BUFFERS_256
#include <wolfssl/certs_test.h>
#include "certs/tls13_certs.h"

#ifndef HS_REPS
#define HS_REPS 10
#endif
#ifndef MEM_BUF_SZ
#define MEM_BUF_SZ (24 * 1024)   /* one handshake flight; ML-DSA-87 server flight ~13 KB */
#endif
#define HS_MAX_ITERS 50
#define CIPHER "TLS13-AES128-GCM-SHA256"

size_t pool_used(void);
size_t pool_peak(void);
void   pool_reset_peak(void);
size_t pool_size(void);

/* ------------------------------------------------------------------ trigger */
#define TRIGGER_GPIO GPIO0
#define TRIGGER_PIN  29U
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

/* ------------------------------------------------------- in-memory transport */
typedef struct membuf {
    unsigned char data[MEM_BUF_SZ];
    int len;
    uint32_t bytes;     /* total bytes written into this direction */
    uint32_t records;   /* TLS records written (send callback calls) */
    int max_fill;
} membuf;

static membuf s_c2s, s_s2c;

static int mem_recv(WOLFSSL *ssl, char *buf, int sz, void *ctx)
{
    membuf *mb = (membuf *)ctx;
    int n;
    (void)ssl;
    if (mb->len == 0)
        return WOLFSSL_CBIO_ERR_WANT_READ;
    n = (sz < mb->len) ? sz : mb->len;
    memcpy(buf, mb->data, (size_t)n);
    memmove(mb->data, mb->data + n, (size_t)(mb->len - n));
    mb->len -= n;
    return n;
}

static int mem_send(WOLFSSL *ssl, char *buf, int sz, void *ctx)
{
    membuf *mb = (membuf *)ctx;
    (void)ssl;
    if (sz < 0 || mb->len > MEM_BUF_SZ - sz)
        return WOLFSSL_CBIO_ERR_WANT_WRITE;
    memcpy(mb->data + mb->len, buf, (size_t)sz);
    mb->len += sz;
    mb->bytes += (uint32_t)sz;
    mb->records++;
    if (mb->len > mb->max_fill) mb->max_fill = mb->len;
    return sz;
}

/* --------------------------------------------------------------- stack paint */
extern uint32_t __StackLimit[];
#define STACK_PAINT 0xA5A5A5A5u
static void StackPaint(void)
{
    uint32_t sp;
    __asm volatile("mov %0, sp" : "=r"(sp));
    for (uint32_t *p = __StackLimit; (uint32_t)p < sp - 256u; p++) *p = STACK_PAINT;
}
static uint32_t StackPeak(void)
{
    extern uint32_t __StackTop[];
    uint32_t *p = __StackLimit;
    while (p < __StackTop && *p == STACK_PAINT) p++;
    return (uint32_t)((uint8_t *)__StackTop - (uint8_t *)p);
}

/* ------------------------------------------------------------ configurations */
typedef enum { CERT_ECDSA_P256, CERT_MLDSA44, CERT_MLDSA65, CERT_MLDSA87 } cert_t;

#ifndef TLS13_PQLIB
#define TLS13_PQLIB 0
#endif
#if TLS13_PQLIB
#include "pqlib.h"
#endif

typedef struct {
    const char *name;
    int group;       /* TLS NamedGroup, the only group both sides offer */
    cert_t cert;     /* server certificate / signature algorithm */
    int dev;         /* crypto-callback device (pqlib.h), INVALID_DEVID = wolfSSL */
} cfg_t;

#if TLS13_PQLIB
/* Pure post-quantum grid (every ML-KEM size x every ML-DSA level) for four
 * maths back ends, against the two classical baselines. The four back ends of
 * one (KEM, DSA) pair run back to back, so drift affects them alike. */
#define W  INVALID_DEVID
#define PQ4(k, d, g, c) \
    {"mlkem" #k "+mldsa" #d "@wolfssl", g, c, W},                  \
    {"mlkem" #k "+mldsa" #d "@wolfssl_cb", g, c, PQLIB_DEV_PASS},  \
    {"mlkem" #k "+mldsa" #d "@pqclean", g, c, PQLIB_DEV_PQCLEAN},  \
    {"mlkem" #k "+mldsa" #d "@pqm4", g, c, PQLIB_DEV_PQM4}
static const cfg_t s_cfgs[] = {
    {"x25519+ecdsa_p256@wolfssl",    WOLFSSL_ECC_X25519,    CERT_ECDSA_P256, W},
    {"secp256r1+ecdsa_p256@wolfssl", WOLFSSL_ECC_SECP256R1, CERT_ECDSA_P256, W},
    PQ4(512, 44,  WOLFSSL_ML_KEM_512,  CERT_MLDSA44),
    PQ4(512, 65,  WOLFSSL_ML_KEM_512,  CERT_MLDSA65),
    PQ4(512, 87,  WOLFSSL_ML_KEM_512,  CERT_MLDSA87),
    PQ4(768, 44,  WOLFSSL_ML_KEM_768,  CERT_MLDSA44),
    PQ4(768, 65,  WOLFSSL_ML_KEM_768,  CERT_MLDSA65),
    PQ4(768, 87,  WOLFSSL_ML_KEM_768,  CERT_MLDSA87),
    PQ4(1024, 44, WOLFSSL_ML_KEM_1024, CERT_MLDSA44),
    PQ4(1024, 65, WOLFSSL_ML_KEM_1024, CERT_MLDSA65),
    PQ4(1024, 87, WOLFSSL_ML_KEM_1024, CERT_MLDSA87),
};
#undef W
#else
static const cfg_t s_cfgs[] = {
    {"x25519+ecdsa_p256",          WOLFSSL_ECC_X25519,        CERT_ECDSA_P256},
    {"secp256r1+ecdsa_p256",       WOLFSSL_ECC_SECP256R1,     CERT_ECDSA_P256},
    {"x25519mlkem768+ecdsa_p256",  WOLFSSL_X25519MLKEM768,    CERT_ECDSA_P256},
    {"x25519mlkem768+mldsa44",     WOLFSSL_X25519MLKEM768,    CERT_MLDSA44},
    {"x25519mlkem768+mldsa65",     WOLFSSL_X25519MLKEM768,    CERT_MLDSA65},
    {"secp256r1mlkem768+mldsa65",  WOLFSSL_SECP256R1MLKEM768, CERT_MLDSA65},
    {"mlkem768+mldsa44",           WOLFSSL_ML_KEM_768,        CERT_MLDSA44},
    {"mlkem768+mldsa65",           WOLFSSL_ML_KEM_768,        CERT_MLDSA65},
    {"mlkem1024+mldsa87",          WOLFSSL_ML_KEM_1024,       CERT_MLDSA87},
};
#endif
#define N_CFG ((int)(sizeof(s_cfgs) / sizeof(s_cfgs[0])))

static int LoadCerts(WOLFSSL_CTX *sctx, WOLFSSL_CTX *cctx, cert_t c)
{
    const unsigned char *cert, *key, *ca;
    long cert_len, key_len, ca_len;
    switch (c) {
    case CERT_ECDSA_P256:   /* wolfSSL test PKI: CA-signed P-256 server cert */
        cert = serv_ecc_der_256;    cert_len = sizeof_serv_ecc_der_256;
        key  = ecc_key_der_256;     key_len  = sizeof_ecc_key_der_256;
        ca   = ca_ecc_cert_der_256; ca_len   = sizeof_ca_ecc_cert_der_256;
        break;
    case CERT_MLDSA44:      /* self-signed: the client trusts the cert itself */
        cert = ca = mldsa44_cert_der; cert_len = ca_len = mldsa44_cert_der_len;
        key  = mldsa44_key_der;       key_len  = mldsa44_key_der_len;
        break;
    case CERT_MLDSA65:
        cert = ca = mldsa65_cert_der; cert_len = ca_len = mldsa65_cert_der_len;
        key  = mldsa65_key_der;       key_len  = mldsa65_key_der_len;
        break;
    default:
        cert = ca = mldsa87_cert_der; cert_len = ca_len = mldsa87_cert_der_len;
        key  = mldsa87_key_der;       key_len  = mldsa87_key_der_len;
        break;
    }
    if (wolfSSL_CTX_use_certificate_buffer(sctx, cert, cert_len, WOLFSSL_FILETYPE_ASN1) != WOLFSSL_SUCCESS)
        return -1;
    if (wolfSSL_CTX_use_PrivateKey_buffer(sctx, key, key_len, WOLFSSL_FILETYPE_ASN1) != WOLFSSL_SUCCESS)
        return -2;
    if (wolfSSL_CTX_load_verify_buffer(cctx, ca, ca_len, WOLFSSL_FILETYPE_ASN1) != WOLFSSL_SUCCESS)
        return -3;
    return 0;
}

/* ------------------------------------------------------------ energy mode */
/* TLS13_ENERGY=1 frames every handshake for the PPK2 (no D0 wire needed):
 *   per configuration: 1 s at 12 MHz (separator), 200 ms busy at 150 MHz
 *   (baseline), 30 ms at 12 MHz; then per handshake:
 *     [wolfSSL_new + set_groups + connect/accept loop at 150 MHz]
 *     30 ms at 12 MHz
 *     [data check, free, status line, UART drain at 150 MHz]
 *     30 ms at 12 MHz
 * so in the current trace the handshake is every second 150 MHz block after
 * the baseline block. The 12 MHz gaps draw ~2.5 mA against ~14 mA. */
#ifndef TLS13_ENERGY
#define TLS13_ENERGY 0
#endif
#define GAP_MS      30u
#define SEP_MS      1000u
#define BASE_MS     200u
#if TLS13_ENERGY
static void DelayCycles(uint32_t n)
{
    uint32_t t0 = dwt_get();
    while ((uint32_t)(dwt_get() - t0) < n) { }
}
#endif
static void LowGap(uint32_t ms)
{
#if TLS13_ENERGY
    DelayCycles(SystemCoreClock / 50u);      /* 20 ms: let the UART drain */
    BOARD_BootClockFRO12M();
    DelayCycles((SystemCoreClock / 1000u) * ms);
    BOARD_BootClockPLL150M();
#else
    (void)ms;
#endif
}

/* One handshake + one application record each way. Returns 0 on success. */
static int OneHandshake(WOLFSSL_CTX *cctx, WOLFSSL_CTX *sctx, const cfg_t *cfg,
                        int idx, int rep)
{
    WOLFSSL *c = NULL, *s = NULL;
    int cdone = 0, sdone = 0, i, rc = 0;
    int cret = WOLFSSL_FATAL_ERROR, sret = WOLFSSL_FATAL_ERROR;
    uint32_t cli = 0, srv = 0, t;
    int group = cfg->group;

    memset(&s_c2s, 0, sizeof(s_c2s));
    memset(&s_s2c, 0, sizeof(s_s2c));
#if TLS13_PQLIB
    pqlib_reset();
#endif
    pool_reset_peak();
    size_t heap0 = pool_used();

    /* Object creation is part of the client / server cost (it seeds the
       DRBG and copies the context's certificate state). */
    LowGap(GAP_MS);                 /* energy mode: handshake block starts here */
    uint32_t d;
    PSIDE(0); t = dwt_get(); c = wolfSSL_new(cctx); d = dwt_get() - t; cli += d;
#if TLS13_PROF
    prof_alloc(P_NEW, d);
#endif
    PSIDE(1); t = dwt_get(); s = wolfSSL_new(sctx); d = dwt_get() - t; srv += d;
#if TLS13_PROF
    prof_alloc(P_NEW, d);
#endif
    PSIDE(-1);
    if (c == NULL || s == NULL) { rc = -10; goto done; }

    /* Timed too: wolfSSL_UseKeyShare() generates the client's key share
       right away (TLSX_KeyShare_Use -> TLSX_KeyShare_GenKey), so leaving it
       out would drop the client's X25519 / ECDH / ML-KEM key generation. */
    int grc_c, grc_s, krc;
    uint32_t c0 = cli, s0 = srv;
    (void)c0; (void)s0;
    PSIDE(0); t = dwt_get(); grc_c = wolfSSL_set_groups(c, &group, 1); cli += dwt_get() - t;
    PSIDE(1); t = dwt_get(); grc_s = wolfSSL_set_groups(s, &group, 1); srv += dwt_get() - t;
    PSIDE(-1);
    if (grc_c != WOLFSSL_SUCCESS || grc_s != WOLFSSL_SUCCESS) { rc = -11; goto done; }
    /* Client sends a key share for exactly this group: no HelloRetryRequest. */
    PSIDE(0); t = dwt_get(); krc = wolfSSL_UseKeyShare(c, (word16)group); cli += dwt_get() - t;
    PSIDE(-1);
#if TLS13_PROF
    prof_side = 0; prof_alloc(P_SETUP, cli - c0);
    prof_side = 1; prof_alloc(P_SETUP, srv - s0);
    prof_side = -1;
    c0 = cli; s0 = srv;
#endif
    if (krc != WOLFSSL_SUCCESS) { rc = -12; goto done; }

    wolfSSL_SetIOReadCtx(c, &s_s2c);
    wolfSSL_SetIOWriteCtx(c, &s_c2s);
    wolfSSL_SetIOReadCtx(s, &s_c2s);
    wolfSSL_SetIOWriteCtx(s, &s_s2c);

    for (i = 0; i < HS_MAX_ITERS && !(cdone && sdone); i++) {
        if (!cdone) {
            PSIDE(0); t = dwt_get(); cret = wolfSSL_connect(c); cli += dwt_get() - t; PSIDE(-1);
            if (cret == WOLFSSL_SUCCESS) cdone = 1;
            else if (wolfSSL_get_error(c, cret) != WOLFSSL_ERROR_WANT_READ) break;
        }
        if (!sdone) {
            PSIDE(1); t = dwt_get(); sret = wolfSSL_accept(s); srv += dwt_get() - t; PSIDE(-1);
            if (sret == WOLFSSL_SUCCESS) sdone = 1;
            else if (wolfSSL_get_error(s, sret) != WOLFSSL_ERROR_WANT_READ) break;
        }
    }
#if TLS13_PROF
    prof_side = 0; prof_alloc(P_IO, cli - c0);
    prof_side = 1; prof_alloc(P_IO, srv - s0);
    prof_side = -1;
#endif
#if TLS13_ENERGY
    BOARD_BootClockFRO12M();        /* energy mode: handshake block ends here */
    DelayCycles((SystemCoreClock / 1000u) * GAP_MS);
    BOARD_BootClockPLL150M();
#endif
    uint32_t c2s = s_c2s.bytes, s2c = s_s2c.bytes;
    uint32_t c2s_rec = s_c2s.records, s2c_rec = s_s2c.records;
    size_t heap_peak = pool_peak() - heap0;

    if (!(cdone && sdone)) {
        rc = -20;
    } else {
        /* Prove the session: 64 bytes each way (not part of the timing). */
        static const char ping[64] = "tls13_mcxn947 client->server application data check........";
        char buf[64];
        if (wolfSSL_write(c, ping, sizeof(ping)) != (int)sizeof(ping) ||
            wolfSSL_read(s, buf, sizeof(buf)) != (int)sizeof(buf) ||
            memcmp(buf, ping, sizeof(ping)) != 0 ||
            wolfSSL_write(s, buf, sizeof(buf)) != (int)sizeof(buf) ||
            wolfSSL_read(c, buf, sizeof(buf)) != (int)sizeof(buf) ||
            memcmp(buf, ping, sizeof(ping)) != 0)
            rc = -30;
    }

    PRINTF("T,hs,%d,%s,%d,rc=%d,err_c=%d,err_s=%d,cli_cyc=%u,srv_cyc=%u,c2s=%u,s2c=%u,"
           "c2s_rec=%u,s2c_rec=%u,iters=%d,heap_peak=%u,group=%s,suite=%s\r\n",
           idx, cfg->name, rep, rc,
           cdone ? 0 : wolfSSL_get_error(c, cret), sdone ? 0 : wolfSSL_get_error(s, sret),
           (unsigned)cli, (unsigned)srv, (unsigned)c2s, (unsigned)s2c,
           (unsigned)c2s_rec, (unsigned)s2c_rec, i, (unsigned)heap_peak,
           (cdone && wolfSSL_get_curve_name(c)) ? wolfSSL_get_curve_name(c) : "-",
           cdone ? wolfSSL_get_cipher(c) : "-");
#if TLS13_PQLIB
    /* Which PQ operations went through the callback, and the time spent in
       it: lib = inside PQClean/pqm4, the rest of cb is adapter glue. */
    PRINTF("T,pq,%d,%s,%d,kg=%u,enc=%u,dec=%u,sign=%u,verify=%u,pass=%u,cb_cyc=%u,lib_cyc=%u\r\n",
           idx, cfg->name, rep, (unsigned)pqlib_stats.n[PQ_KG], (unsigned)pqlib_stats.n[PQ_ENC],
           (unsigned)pqlib_stats.n[PQ_DEC], (unsigned)pqlib_stats.n[PQ_SIGN],
           (unsigned)pqlib_stats.n[PQ_VERIFY], (unsigned)pqlib_stats.n[PQ_PASS],
           (unsigned)pqlib_stats.cb_cyc, (unsigned)pqlib_stats.lib_cyc);
    PRINTF("T,pqdbg,%d,last_type=%d,sub=%d,lv=%d,rc=%d\r\n", idx, pqlib_stats.last_type,
           pqlib_stats.last_sub, pqlib_stats.last_lv, pqlib_stats.last_rc);
#endif
done:
    if (rc == -10 || rc == -11 || rc == -12)
        PRINTF("T,hs,%d,%s,%d,rc=%d\r\n", idx, cfg->name, rep, rc);
    wolfSSL_free(c);
    wolfSSL_free(s);
    return rc;
}

int main(void)
{
    BOARD_InitHardware();
    dwt_init();
    TriggerInit();
    GPIO_PinWrite(TRIGGER_GPIO, TRIGGER_PIN, 0);

    int irc = wolfSSL_Init();
#if TLS13_PQLIB
    int prc = pqlib_init();
    PRINTF("\r\nT,pqlib,init_rc=%d\r\n", prc);
#endif
    PRINTF("\r\nT,boot,core_hz=%u,wolfssl=%s,math=%s,energy=%d,n_cfg=%d,reps=%d,pool=%u,init_rc=%d\r\n",
           (unsigned)SystemCoreClock, LIBWOLFSSL_VERSION_STRING, TLS13_MATH_NAME, TLS13_ENERGY, N_CFG, HS_REPS,
           (unsigned)pool_size(), irc);

    for (uint32_t round = 1;; round++) {
        for (int i = 0; i < N_CFG; i++) {
            const cfg_t *cfg = &s_cfgs[i];
            WOLFSSL_CTX *cctx = wolfSSL_CTX_new(wolfTLSv1_3_client_method());
            WOLFSSL_CTX *sctx = wolfSSL_CTX_new(wolfTLSv1_3_server_method());
            int rc = (cctx && sctx) ? 0 : -1;
            if (rc == 0 && (wolfSSL_CTX_set_cipher_list(cctx, CIPHER) != WOLFSSL_SUCCESS ||
                            wolfSSL_CTX_set_cipher_list(sctx, CIPHER) != WOLFSSL_SUCCESS))
                rc = -4;
#if TLS13_PQLIB
            if (rc == 0 && cfg->dev != INVALID_DEVID &&
                (wolfSSL_CTX_SetDevId(cctx, cfg->dev) != WOLFSSL_SUCCESS ||
                 wolfSSL_CTX_SetDevId(sctx, cfg->dev) != WOLFSSL_SUCCESS))
                rc = -5;
#endif
            if (rc == 0) rc = LoadCerts(sctx, cctx, cfg->cert);
            if (rc == 0) {
                wolfSSL_CTX_SetIORecv(cctx, mem_recv);
                wolfSSL_CTX_SetIOSend(cctx, mem_send);
                wolfSSL_CTX_SetIORecv(sctx, mem_recv);
                wolfSSL_CTX_SetIOSend(sctx, mem_send);
            }
            PRINTF("T,ctx,%d,%s,rc=%d,heap_after_ctx=%u\r\n", i, cfg->name, rc,
                   (unsigned)pool_used());

            StackPaint();
#if TLS13_ENERGY
            LowGap(SEP_MS);                                   /* separator   */
            DelayCycles((SystemCoreClock / 1000u) * BASE_MS); /* baseline    */
#endif
            if (rc == 0) {
                GPIO_PinWrite(TRIGGER_GPIO, TRIGGER_PIN, 1);
                int nok = 0;
#if TLS13_PROF
                prof_clear();
                int sample = (i == 0 || i == 7);   /* x25519+ecdsa, mlkem768+mldsa65 */
                if (sample) prof_pc_start();
#endif
                for (int r = 0; r < HS_REPS; r++) {
                    if (OneHandshake(cctx, sctx, cfg, i, r) != 0) break;
                    nok++;
                }
                GPIO_PinWrite(TRIGGER_GPIO, TRIGGER_PIN, 0);
#if TLS13_PROF
                if (sample) {
                    prof_pc_stop();
                    for (int sd = 0; sd < 2; sd++) {
                        PRINTF("T,pcs,%d,%s,%s,n=%d,hz=%u,other=%u\r\n", i, cfg->name,
                               sd ? "server" : "client", nok, 20000u, (unsigned)prof_pc_other[sd]);
                        for (uint32_t k = 0; k < PC_BUCKETS_H; k++)
                            if (prof_pc[sd][k])
                                PRINTF("T,pc,%d,%s,%x,%u\r\n", i, sd ? "server" : "client",
                                       (unsigned)(k << PC_SHIFT_H), (unsigned)prof_pc[sd][k]);
                    }
                }
                /* totals over nok handshakes; inclusive cycles per function */
                for (int sd = 0; sd < 2; sd++) {
                    PRINTF("T,prof,%d,%s,%s,n=%d,top_cyc=%u\r\n", i, cfg->name,
                           sd ? "server" : "client", nok, (unsigned)prof_top[sd]);
                    for (int k = 0; k < PROF_N; k++)
                        if (prof_tab[sd][k].calls)
                            PRINTF("T,pf,%d,%s,%s,%s,calls=%u,cyc=%u\r\n", i, cfg->name,
                                   sd ? "server" : "client", prof_name[k],
                                   (unsigned)prof_tab[sd][k].calls, (unsigned)prof_tab[sd][k].cyc);
                }
#else
                (void)nok;
#endif
            }
            PRINTF("T,cfg,%d,%s,stack_peak=%u\r\n", i, cfg->name, (unsigned)StackPeak());
            wolfSSL_CTX_free(cctx);
            wolfSSL_CTX_free(sctx);
        }
        PRINTF("T,end,%u\r\n", (unsigned)round);
    }
}
