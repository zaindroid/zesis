/* pool_alloc.c - static-pool allocator for wolfSSL on bare metal (no heap),
 * copied from pqc_energy_mcxn947/pool_alloc.c with a high-water mark added:
 * pool_used() is the bytes currently allocated (including block headers) and
 * pool_peak() the maximum since the last pool_reset_peak().
 */
#include <stddef.h>
#include <stdint.h>
#include <string.h>
#ifndef TLS13_PROF
#define TLS13_PROF 0
#endif
#if TLS13_PROF
#include "dwt.h"
#include "prof.h"
#endif

/* ---------------- static-pool allocator (no heap on bare metal) ------------- */
#ifndef POOL_SIZE
#define POOL_SIZE (184u * 1024u)
#endif
static unsigned char g_pool[POOL_SIZE] __attribute__((aligned(16)));

typedef struct pool_hdr {
    size_t            size;
    struct pool_hdr  *next;
    size_t            free;
    size_t            pad;
} pool_hdr_t;

static pool_hdr_t *g_head;
static size_t g_used, g_peak;   /* bytes in use incl. headers, and its high-water mark */

/* Optional second arena (POOL2_ADDR/POOL2_SIZE), chained after the first.
 * First-fit searches the SRAM pool first; blocks only merge when they are
 * adjacent, so the two arenas never merge. Used by the TLS13_PQLIB build,
 * whose large stack leaves too little SRAM for wolfSSL's ML-DSA-87 signing. */
static size_t pool_total(void)
{
#ifdef POOL2_SIZE
    return POOL_SIZE + POOL2_SIZE;
#else
    return POOL_SIZE;
#endif
}
static void pool_init(void)
{
    g_head = (pool_hdr_t *)g_pool;
    g_head->size = POOL_SIZE - sizeof(pool_hdr_t);
    g_head->next = NULL;
    g_head->free = 1;
#ifdef POOL2_SIZE
    pool_hdr_t *b = (pool_hdr_t *)(uintptr_t)POOL2_ADDR;
    b->size = POOL2_SIZE - sizeof(pool_hdr_t);
    b->next = NULL;
    b->free = 1;
    g_head->next = b;
#endif
}

#if TLS13_PROF
static void *pool_malloc_(size_t n);
static void pool_free_(void *p);
void *wolf_pqc_malloc(size_t n)
{
    uint32_t t = dwt_get();
    void *p = pool_malloc_(n);
    prof_alloc(P_MALLOC, dwt_get() - t);
    return p;
}
void wolf_pqc_free(void *p)
{
    uint32_t t = dwt_get();
    pool_free_(p);
    if (p) prof_alloc(P_FREE, dwt_get() - t);
}
#define wolf_pqc_malloc pool_malloc_
#define wolf_pqc_free   pool_free_
static
#endif
void *wolf_pqc_malloc(size_t n)
{
    pool_hdr_t *h;
    size_t need = (n + 15u) & ~(size_t)15u;

    if (g_head == NULL) pool_init();
    for (h = g_head; h != NULL; h = h->next) {
        if (h->free && h->size >= need) {
            if (h->size >= need + sizeof(pool_hdr_t) + 16u) {
                pool_hdr_t *sp = (pool_hdr_t *)((unsigned char *)h
                                                + sizeof(pool_hdr_t) + need);
                sp->size = h->size - need - sizeof(pool_hdr_t);
                sp->free = 1;
                sp->next = h->next;
                h->size = need;
                h->next = sp;
            }
            h->free = 0;
            g_used += h->size + sizeof(pool_hdr_t);
            if (g_used > g_peak) g_peak = g_used;
            return (void *)((unsigned char *)h + sizeof(pool_hdr_t));
        }
    }
    return NULL;
}

#if TLS13_PROF
static
#endif
void wolf_pqc_free(void *p)
{
    pool_hdr_t *h;
    if (p == NULL) return;
    h = (pool_hdr_t *)((unsigned char *)p - sizeof(pool_hdr_t));
    h->free = 1;
    g_used -= h->size + sizeof(pool_hdr_t);
    for (h = g_head; h != NULL; ) {
        if (h->free && h->next != NULL && h->next->free &&
            (unsigned char *)h + sizeof(pool_hdr_t) + h->size
                == (unsigned char *)h->next) {
            h->size += sizeof(pool_hdr_t) + h->next->size;
            h->next = h->next->next;
        } else {
            h = h->next;
        }
    }
}

#if TLS13_PROF
#undef wolf_pqc_malloc
#undef wolf_pqc_free
#endif
void *wolf_pqc_calloc(size_t n, size_t sz)
{
    size_t total = n * sz;
    void  *p = wolf_pqc_malloc(total);
    if (p != NULL) memset(p, 0, total);
    return p;
}

void *wolf_pqc_realloc(void *p, size_t n)
{
    pool_hdr_t *h;
    void *np;
    if (p == NULL) return wolf_pqc_malloc(n);
    h = (pool_hdr_t *)((unsigned char *)p - sizeof(pool_hdr_t));
    if (h->size >= n) return p;
    np = wolf_pqc_malloc(n);
    if (np != NULL) {
        memcpy(np, p, h->size);
        wolf_pqc_free(p);
    }
    return np;
}

size_t pool_used(void) { return g_used; }
size_t pool_peak(void) { return g_peak; }
void   pool_reset_peak(void) { g_peak = g_used; }
size_t pool_size(void) { return pool_total(); }

/* Hash-DRBG seed for wolfSSL (CUSTOM_RAND_GENERATE_SEED). Deterministic so runs
 * repeat exactly; the state advances, so every DRBG instance gets a new seed.
 * Benchmark only: NOT a secure entropy source. */
static uint32_t g_seed_state = 0x12345678u;
int tls13_bench_seed(unsigned char *out, unsigned int sz);
int tls13_bench_seed(unsigned char *out, unsigned int sz)
{
    unsigned int i;
    for (i = 0; i < sz; i++) {
        g_seed_state = g_seed_state * 1664525u + 1013904223u;
        out[i] = (unsigned char)(g_seed_state >> 24);
    }
    return 0;
}

/* TLS13_PQLIB: PQClean's fips202 calls malloc/free; the link wraps both
 * (-Wl,--wrap=malloc,--wrap=free) so they come from the same static pool. */
void *__wrap_malloc(size_t n);
void  __wrap_free(void *p);
void *__wrap_malloc(size_t n) { return wolf_pqc_malloc(n); }
void  __wrap_free(void *p)    { wolf_pqc_free(p); }
