#ifndef PQLIB_H
#define PQLIB_H
#include <stdint.h>

/* crypto-callback device ids (see pqlib.c); INVALID_DEVID = wolfSSL native */
#define PQLIB_DEV_PASS    1
#define PQLIB_DEV_PQCLEAN 2
#define PQLIB_DEV_PQM4    3

enum { PQ_KG, PQ_ENC, PQ_DEC, PQ_SIGN, PQ_VERIFY, PQ_PASS, PQ_N };
typedef struct {
    uint32_t n[PQ_N];     /* calls handled, per operation (PQ_PASS: PK calls passed through) */
    uint32_t cb_cyc;      /* cycles inside the callback, all calls */
    uint32_t lib_cyc;     /* of which inside PQClean / pqm4 */
    int last_type, last_sub, last_lv, last_rc;   /* debug: last call handled or refused */
} pqlib_stats_t;
extern pqlib_stats_t pqlib_stats;

int  pqlib_init(void);
void pqlib_reset(void);
#endif
