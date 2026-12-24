/*
 * AmiWave ARM renderer (AAR app, A32, freestanding) - see src/awarm.h.
 * Runs hqrender.c, rgbgfx.c and viz.c natively on the ZZ9000's second core.
 */
#include <stddef.h>
#include <stdint.h>
#include "aar/app.h"
#include "aar/note.h"
#include "awarm.h"
#include "hqrender.h"
#include "viz.h"

AAR_NOTE(256u * 1024u, 0, 0, 0)

void *memset(void *, int, size_t);
void *memcpy(void *, const void *, size_t);

/* ---- heap: first fit, grown from the app heap as the window needs it ---- */

struct HBlk { uint32_t size, pad[3]; };
static uint8_t *heap_base;
static uint32_t heap_size;

/* adds a free block of at least `want` bytes at the end; it only ever grows
   here, so the new memory follows the old */
static int heap_more(uint32_t want)
{
    uint32_t step = (want + 16u + AAR_HEAP_GRANULE - 1u) & ~(uint32_t)(AAR_HEAP_GRANULE - 1u), size;
    void *old = 0;
    uint8_t *end;
    if (aar_heap_grow(step, &old) != AAR_OK) return 0;
    if (!heap_base) heap_base = (uint8_t *)(((uintptr_t)old + 15u) & ~(uintptr_t)15u);
    end = heap_base + heap_size;
    size = (uint32_t)((uint8_t *)old + step - end) & ~15u;
    ((struct HBlk *)end)->size = size;
    heap_size += size;
    return 1;
}

static void *heap_find(size_t n)
{
    uint8_t *p = heap_base, *end = heap_base + heap_size;
    uint32_t need = (uint32_t)((n + sizeof(struct HBlk) + 15u) & ~15u);
    while (p < end) {
        struct HBlk *b = (struct HBlk *)p;
        uint32_t sz = b->size & ~1u;
        if (!(b->size & 1u)) {
            while (p + sz < end && !(((struct HBlk *)(p + sz))->size & 1u)) sz += ((struct HBlk *)(p + sz))->size;
            b->size = sz;
            if (sz >= need) {
                if (sz - need >= 64u) { ((struct HBlk *)(p + need))->size = sz - need; sz = need; }
                b->size = sz | 1u;
                return p + sizeof(struct HBlk);
            }
        }
        if (!sz) break;
        p += sz;
    }
    return 0;
}

void *malloc(size_t n)
{
    void *p = heap_find(n);
    if (!p && heap_more((uint32_t)n + 2u * sizeof(struct HBlk))) p = heap_find(n);
    return p;
}

void *calloc(size_t n, size_t s) { void *p = malloc(n * s); if (p) memset(p, 0, n * s); return p; }
void free(void *ptr) { if (ptr) ((struct HBlk *)((uint8_t *)ptr - sizeof(struct HBlk)))->size &= ~1u; }
size_t strlen(const char *s) { const char *p = s; while (*p) p++; return (size_t)(p - s); }

/* ---- big-endian helpers -------------------------------------------------- */

static inline uint32_t be32(uint32_t v) { return __builtin_bswap32(v); }
static inline uint32_t rd(const volatile uint8_t *blk, int word) { return be32(((const volatile uint32_t *)blk)[word]); }
static inline void wr(volatile uint8_t *blk, int word, uint32_t v) { ((volatile uint32_t *)blk)[word] = be32(v); }

static void put_be32(uint8_t *m, uint32_t v) { m[0] = (uint8_t)(v >> 24); m[1] = (uint8_t)(v >> 16); m[2] = (uint8_t)(v >> 8); m[3] = (uint8_t)v; }
static uint32_t get_be32(const uint8_t *m) { return ((uint32_t)m[0] << 24) | ((uint32_t)m[1] << 16) | ((uint32_t)m[2] << 8) | m[3]; }

/* ---- the frame --------------------------------------------------------------- */

static volatile uint8_t *blk;
static uint32_t blk_bytes;
static uint32_t *fb;            /* the renderer's own ARGB picture */
static uint32_t fb_w, fb_h;
static struct HQState st;
static struct Viz viz;
static int lit[64], peakrow[64];
static short scope[256];
static unsigned char cols[27];

/* one pixel 0xAARRGGBB into the screen's format (CyberGraphX numbering) */
static void convert(uint8_t *d, const uint32_t *s, uint32_t n, uint32_t fmt)
{
    uint32_t i;
    for (i = 0; i < n; i++) {
        uint32_t p = s[i], r = (p >> 16) & 255u, g = (p >> 8) & 255u, b = p & 255u, v;
        switch (fmt) {
        case 1: v = ((r >> 3) << 10) | ((g >> 3) << 5) | (b >> 3); d[0] = (uint8_t)(v >> 8); d[1] = (uint8_t)v; d += 2; break;   /* RGB15 */
        case 2: v = ((b >> 3) << 10) | ((g >> 3) << 5) | (r >> 3); d[0] = (uint8_t)(v >> 8); d[1] = (uint8_t)v; d += 2; break;   /* BGR15 */
        case 3: v = ((r >> 3) << 10) | ((g >> 3) << 5) | (b >> 3); d[1] = (uint8_t)(v >> 8); d[0] = (uint8_t)v; d += 2; break;   /* RGB15PC */
        case 4: v = ((b >> 3) << 10) | ((g >> 3) << 5) | (r >> 3); d[1] = (uint8_t)(v >> 8); d[0] = (uint8_t)v; d += 2; break;   /* BGR15PC */
        case 5: v = ((r >> 3) << 11) | ((g >> 2) << 5) | (b >> 3); d[0] = (uint8_t)(v >> 8); d[1] = (uint8_t)v; d += 2; break;   /* RGB16 */
        case 6: v = ((b >> 3) << 11) | ((g >> 2) << 5) | (r >> 3); d[0] = (uint8_t)(v >> 8); d[1] = (uint8_t)v; d += 2; break;   /* BGR16 */
        case 7: v = ((r >> 3) << 11) | ((g >> 2) << 5) | (b >> 3); d[1] = (uint8_t)(v >> 8); d[0] = (uint8_t)v; d += 2; break;   /* RGB16PC */
        case 8: v = ((b >> 3) << 11) | ((g >> 2) << 5) | (r >> 3); d[1] = (uint8_t)(v >> 8); d[0] = (uint8_t)v; d += 2; break;   /* BGR16PC */
        case 9: d[0] = (uint8_t)r; d[1] = (uint8_t)g; d[2] = (uint8_t)b; d += 3; break;      /* RGB24 */
        case 10: d[0] = (uint8_t)b; d[1] = (uint8_t)g; d[2] = (uint8_t)r; d += 3; break;     /* BGR24 */
        case 11: d[0] = 255; d[1] = (uint8_t)r; d[2] = (uint8_t)g; d[3] = (uint8_t)b; d += 4; break;   /* ARGB32 */
        case 12: d[0] = (uint8_t)b; d[1] = (uint8_t)g; d[2] = (uint8_t)r; d[3] = 255; d += 4; break;   /* BGRA32 */
        default: d[0] = (uint8_t)r; d[1] = (uint8_t)g; d[2] = (uint8_t)b; d[3] = 255; d += 4; break;   /* RGBA32 */
        }
    }
}

static void swap_words(void *p, uint32_t bytes)
{
    uint32_t *w = (uint32_t *)p, i;
    for (i = 0; i < bytes / 4u; i++) w[i] = be32(w[i]);
}

static int nrect;
static uint16_t rect[AWA_MAX_RECTS][4];

static void add_rect(int x, int y, int w, int h)
{
    if (w <= 0 || h <= 0) return;
    if (nrect >= AWA_MAX_RECTS) {           /* too many: one box around everything */
        int i, x0 = x, y0 = y, x1 = x + w, y1 = y + h;
        for (i = 0; i < nrect; i++) {
            if (rect[i][0] < x0) x0 = rect[i][0];
            if (rect[i][1] < y0) y0 = rect[i][1];
            if (rect[i][0] + rect[i][2] > x1) x1 = rect[i][0] + rect[i][2];
            if (rect[i][1] + rect[i][3] > y1) y1 = rect[i][1] + rect[i][3];
        }
        nrect = 1;
        rect[0][0] = (uint16_t)x0; rect[0][1] = (uint16_t)y0; rect[0][2] = (uint16_t)(x1 - x0); rect[0][3] = (uint16_t)(y1 - y0);
        return;
    }
    rect[nrect][0] = (uint16_t)x; rect[nrect][1] = (uint16_t)y; rect[nrect][2] = (uint16_t)w; rect[nrect][3] = (uint16_t)h;
    nrect++;
}

/* Every rectangle is a separate copy for the card: join two when that adds
   few pixels. The picture is complete, so the extra ones are right too. */
#define JOIN_PIXELS 4096u
static void join_rects(void)
{
    int i, k;
    for (i = 0; i < nrect; i++)
        for (k = i + 1; k < nrect; k++) {
            uint16_t *a = rect[i], *b = rect[k];
            uint32_t x0 = a[0] < b[0] ? a[0] : b[0], y0 = a[1] < b[1] ? a[1] : b[1];
            uint32_t x1 = a[0] + a[2] > b[0] + b[2] ? a[0] + a[2] : b[0] + b[2];
            uint32_t y1 = a[1] + a[3] > b[1] + b[3] ? a[1] + a[3] : b[1] + b[3];
            if ((x1 - x0) * (y1 - y0) > (uint32_t)a[2] * a[3] + (uint32_t)b[2] * b[3] + JOIN_PIXELS) continue;
            a[0] = (uint16_t)x0; a[1] = (uint16_t)y0; a[2] = (uint16_t)(x1 - x0); a[3] = (uint16_t)(y1 - y0);
            memcpy(b, rect[--nrect], sizeof(rect[0]));
            k = i;                  /* the bigger one may reach others now */
        }
}

static uint32_t draw(void)
{
    volatile uint8_t *h = blk + AWA_STATE_OFF;
    uint32_t w = rd(h, AWA_H_W), ht = rd(h, AWA_H_H), fmt = rd(h, AWA_H_PIXFMT), bpp = rd(h, AWA_H_BPP);
    uint32_t has = rd(h, AWA_H_HAS), i;
    int force = 0;

    if (rd(h, AWA_H_HQ_SIZE) != sizeof(struct HQState) ||
        rd(h, AWA_H_HQ_NRECTS) != offsetof(struct HQState, nrects) ||
        rd(h, AWA_H_HQ_TITLE) != offsetof(struct HQState, title) ||
        rd(h, AWA_H_VIZ_SIZE) != sizeof(struct Viz) ||
        rd(h, AWA_H_VIZ_HIST) != offsetof(struct Viz, hist) ||
        rd(h, AWA_H_VIZ_BANDS) != VIZ_BANDS)
        return 1;
    if (!w || !ht || w > 4096u || ht > 4096u || bpp < 2u || bpp > 4u ||
        AWA_PIX_OFF + w * ht * bpp > blk_bytes)
        return 3;
    if (w != fb_w || ht != fb_h) {
        free(fb);
        hq_free();
        fb = (uint32_t *)malloc(w * ht * 4u);
        if (!fb) { fb_w = fb_h = 0; return 2; }
        fb_w = w; fb_h = ht;
        force = 1;
    }

    /* the 68k's state, into our byte order */
    memcpy(&st, (const void *)(blk + AWA_HQ_OFF), sizeof(st));
    swap_words(&st, offsetof(struct HQState, nrects));
    memcpy(cols, (const void *)(blk + AWA_COL_OFF), sizeof(cols));
    st.grad = (const unsigned char (*)[3])cols;
    st.peak = cols + 15;
    st.bg = (const unsigned char (*)[3])(cols + 18);
    memcpy(lit, (const void *)(blk + AWA_ARR_OFF), sizeof(lit));
    memcpy(peakrow, (const void *)(blk + AWA_ARR_OFF + sizeof(lit)), sizeof(peakrow));
    swap_words(lit, sizeof(lit));
    swap_words(peakrow, sizeof(peakrow));
    memcpy(scope, (const void *)(blk + AWA_ARR_OFF + 2 * sizeof(lit)), sizeof(scope));
    for (i = 0; i < 256; i++) scope[i] = (short)__builtin_bswap16((uint16_t)scope[i]);
    st.lit = (has & 1u) ? lit : 0;
    st.peakrow = (has & 2u) ? peakrow : 0;
    st.scope = (has & 4u) ? scope : 0;
    if (has & 8u) {
        memcpy(&viz, (const void *)(blk + AWA_VIZ_OFF), sizeof(viz));
        swap_words(&viz, offsetof(struct Viz, hist));
        swap_words((uint8_t *)&viz + offsetof(struct Viz, nhist), sizeof(viz) - offsetof(struct Viz, nhist));
        st.viz = &viz;
    } else
        st.viz = 0;
    st.title = (has & 16u) ? (const char *)(blk + AWA_TXT_OFF) : 0;
    st.artist = (has & 32u) ? (const char *)(blk + AWA_TXT_OFF + 256) : 0;
    st.status = (has & 64u) ? (const char *)(blk + AWA_TXT_OFF + 512) : 0;
    st.w = (int)w; st.h = (int)ht;
    if (force) st.force_full = 1;

    if (!hq_render(&st, fb)) return 2;

    nrect = 0;
    add_rect(st.dirty_x, st.dirty_y, st.dirty_w, st.dirty_h);
    add_rect(st.dirty2_x, st.dirty2_y, st.dirty2_w, st.dirty2_h);
    for (i = 0; i < (uint32_t)st.nrects; i++) add_rect(st.rects[i].x, st.rects[i].y, st.rects[i].w, st.rects[i].h);
    join_rects();

    /* convert what changed into the screen's format */
    {
        uint32_t k, pitch = w * bpp;
        for (k = 0; k < (uint32_t)nrect; k++) {
            uint32_t x = rect[k][0], y = rect[k][1], rw = rect[k][2], rh = rect[k][3], row;
            if (x >= w || y >= ht) continue;
            if (x + rw > w) rw = w - x;
            if (y + rh > ht) rh = ht - y;
            for (row = 0; row < rh; row++)
                convert((uint8_t *)(blk + AWA_PIX_OFF + (y + row) * pitch + x * bpp), fb + (y + row) * w + x, rw, fmt);
            aar_publish((const void *)(blk + AWA_PIX_OFF + y * pitch), (uint64_t)rh * pitch);
        }
        wr(h, AWA_H_PITCH, pitch);
        wr(h, AWA_H_NRECTS, (uint32_t)nrect);
        for (k = 0; k < (uint32_t)nrect; k++) {
            wr(h, AWA_H_RECTS + (int)k * 2, ((uint32_t)rect[k][0] << 16) | rect[k][1]);
            wr(h, AWA_H_RECTS + (int)k * 2 + 1, ((uint32_t)rect[k][2] << 16) | rect[k][3]);
        }
    }
    return 0;
}

static void send(uint32_t tag, uint32_t a, uint32_t b)
{
    uint8_t m[AAR_MSG_BYTES];
    memset(m, 0, sizeof(m));
    put_be32(m, tag);
    put_be32(m + 4, a);
    put_be32(m + 8, b);
    while (aar_msg_send(m) == AAR_E_BUSY && !aar_should_stop()) aar_sleep_us(500u);
}

/* a new shared block, in whole MiB; the 68k no longer uses the old one */
static void new_block(uint32_t bytes)
{
    aar_shared s;
    if (blk) aar_shared_free((void *)blk);
    blk = 0;
    blk_bytes = 0;
    memset(&s, 0, sizeof(s));
    if (aar_shared_alloc(((uint64_t)bytes + 0xfffffu) & ~(uint64_t)0xfffffu, 4096u, 0u, &s) == AAR_OK) {
        blk = (volatile uint8_t *)s.ptr;
        blk_bytes = (uint32_t)s.bytes;
        wr(blk, AWA_H_MAGIC, AWA_TAG('A', 'W', 'A', 'R'));
        aar_publish((const void *)blk, 64u);
    }
    send(AWA_HELO, s.haddr, blk_bytes);
}

int aar_main(int argc, char **argv)
{
    uint8_t m[AAR_MSG_BYTES];
    (void)argc; (void)argv;

    new_block(1u << 20);
    for (;;) {
        int w = aar_msg_wait(2000000u);
        if (w == AAR_E_TIMEDOUT) continue;
        if (w != AAR_OK) return 0;          /* asked to stop */
        while (aar_msg_poll(m) == 1) {
            uint32_t tag = get_be32(m), seq = get_be32(m + 4), r;
            if (tag == AWA_QUIT) return 0;
            if (tag == AWA_SIZE) { new_block(seq); continue; }
            if (tag != AWA_DRAW || !blk) continue;
            aar_acquire((const void *)blk, (uint64_t)AWA_PIX_OFF);
            r = draw();
            wr(blk, AWA_H_STATUS, r);
            wr(blk, AWA_H_DONE, seq);
            aar_publish((const void *)blk, (uint64_t)AWA_PIX_OFF);
            send(AWA_DONE, seq, r);
        }
    }
}
