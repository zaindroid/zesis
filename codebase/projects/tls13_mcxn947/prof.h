/* prof.h - handshake profiler (see prof.c) */
#ifndef TLS13_PROF_H
#define TLS13_PROF_H
#include <stdint.h>

#define PROF_LIST                                         \
    X(P_MLDSA_SIGN, "mldsa_sign")                         \
    X(P_MLDSA_VERIFYCTX, "mldsa_verify_ctx")              \
    X(P_MLDSA_VERIFY, "mldsa_verify")                     \
    X(P_MLDSA_PRIVDEC, "mldsa_priv_decode")               \
    X(P_MLDSA_PUBDEC, "mldsa_pub_decode")                 \
    X(P_MLKEM_MAKEKEY, "mlkem_makekey")                   \
    X(P_MLKEM_ENCAPS, "mlkem_encaps")                     \
    X(P_MLKEM_DECAPS, "mlkem_decaps")                     \
    X(P_MLKEM_DECPRIV, "mlkem_priv_decode")               \
    X(P_MLKEM_DECPUB, "mlkem_pub_decode")                 \
    X(P_MLKEM_ENCPRIV, "mlkem_priv_encode")               \
    X(P_MLKEM_ENCPUB, "mlkem_pub_encode")                 \
    X(P_PARSECERT, "parse_cert")                          \
    X(P_X25519_MAKE, "x25519_makekey")                    \
    X(P_X25519_SHARED, "x25519_shared")                   \
    X(P_ECC_MAKE, "ecc_makekey")                          \
    X(P_ECC_SHARED, "ecc_shared")                         \
    X(P_ECC_SIGN, "ecdsa_sign")                           \
    X(P_ECC_VERIFY, "ecdsa_verify")                       \
    X(P_SHA256_UPD, "sha256_update")                      \
    X(P_SHA256_FIN, "sha256_final")                       \
    X(P_HMAC_UPD, "hmac_update")                          \
    X(P_GCM_ENC, "aesgcm_enc")                            \
    X(P_GCM_DEC, "aesgcm_dec")                            \
    X(P_GCM_ENC_EX, "aesgcm_enc_ex")                      \
    X(P_MEMCPY, "memcpy")                                 \
    X(P_MEMSET, "memset")                                 \
    X(P_MEMMOVE, "memmove")                               \
    X(P_MALLOC, "malloc")                                 \
    X(P_FREE, "free")                                     \
    X(P_NEW, "phase_new")                                 \
    X(P_SETUP, "phase_groups_keyshare")                   \
    X(P_IO, "phase_connect_accept")

enum {
#define X(id, name) id,
    PROF_LIST
#undef X
    PROF_N
};

typedef struct { uint32_t cyc, calls; } prof_ent_t;

extern volatile int prof_side;
extern prof_ent_t prof_tab[2][PROF_N];
extern uint32_t prof_top[2];
extern const char *const prof_name[PROF_N];

void prof_clear(void);
#define PC_SHIFT_H 6
#define PC_BUCKETS_H (0x50000u >> PC_SHIFT_H)
extern uint16_t prof_pc[2][PC_BUCKETS_H];
extern uint32_t prof_pc_other[2];
void prof_pc_start(void);
void prof_pc_stop(void);
void prof_alloc(int id, uint32_t d);
#endif
