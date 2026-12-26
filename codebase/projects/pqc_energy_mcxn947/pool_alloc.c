/*
 * th_pqc_support.c — bare-metal support for the PQC suites in the
 * SecureMark-V2 self-hosted harness.
 *
 * Two services the native wolfSSL crypto library needs on a Cortex-M33 with
 * no OS, both wired in through user_settings.h:
 *
 *   XMALLOC_OVERRIDE -> wolf_pqc_malloc/free/realloc over a fixed static pool
 *                       (wolfSSL otherwise calls malloc and returns MEMORY_E)
 *   CUSTOM_RAND_GENERATE_BLOCK -> custom_rand_block, a deterministic generator
 *                       so the regression CRCs are stable across runs
 *
 * Also provides crc32() for the synthesized regression checksum.
 */
#include <stddef.h>
#include <stdint.h>
#include <string.h>

/* ---------------- static-pool allocator (no heap on bare metal) ------------- */
#define POOL_SIZE (160u * 1024u)
static unsigned char g_pool[POOL_SIZE] __attribute__((aligned(16)));

typedef struct pool_hdr {
    size_t            size;
    struct pool_hdr  *next;
    size_t            free;
    size_t            pad;
} pool_hdr_t;

static pool_hdr_t *g_head;

static void pool_init(void)
{
    g_head = (pool_hdr_t *)g_pool;
    g_head->size = POOL_SIZE - sizeof(pool_hdr_t);
    g_head->next = NULL;
    g_head->free = 1;
}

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
            return (void *)((unsigned char *)h + sizeof(pool_hdr_t));
        }
    }
    return NULL;
}

void wolf_pqc_free(void *p)
{
    pool_hdr_t *h;
    if (p == NULL) return;
    h = (pool_hdr_t *)((unsigned char *)p - sizeof(pool_hdr_t));
    h->free = 1;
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

/* ---------------- deterministic RNG for reproducible regression CRCs -------- */
static uint32_t g_rand_state = 0x12345678u;

int custom_rand_block(unsigned char *out, unsigned int sz);
int custom_rand_block(unsigned char *out, unsigned int sz)
{
    unsigned int i;
    for (i = 0; i < sz; i++) {
        g_rand_state = g_rand_state * 1664525u + 1013904223u;
        out[i] = (unsigned char)(g_rand_state >> 24);
    }
    return 0;
}

void th_pqc_seed_reset(uint32_t seed) { g_rand_state = seed; }

/* ---------------- CRC-32 (IEEE 802.3, reflected, poly 0xEDB88320) ----------- */
uint32_t th_pqc_crc32(const uint8_t *d, uint32_t n)
{
    uint32_t crc = 0xFFFFFFFFu, i, j;
    for (i = 0; i < n; i++) {
        crc ^= d[i];
        for (j = 0; j < 8; j++)
            crc = (crc >> 1) ^ (0xEDB88320u & (uint32_t)(-(int32_t)(crc & 1u)));
    }
    return ~crc;
}
