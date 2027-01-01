/*
 * AmiWave ARM renderer (AAR app, A32, freestanding) - see src/awarm.h.
 * Runs hqrender.c, rgbgfx.c and viz.c natively on the ZZ9000's second core.
 *
 * With -DAW_FRACTAL it is ARMFractal.arm instead: the Fractals' formulas and
 * drawing (tools/fractalcalc.h, tools/fractal.h) for tools/fractals.c.
 */
#include <stddef.h>
#include <stdint.h>
#include "aar/app.h"
#include "aar/note.h"
#include "awarm.h"
#include "awversion.h"

#ifdef AW_FRACTAL
static const char version[] __attribute__((used)) = AW_VERSTAG("ARMFractal.arm");
#else
static const char version[] __attribute__((used)) = AW_VERSTAG("AmiWave.arm");
#include "hqrender.h"
#include "viz.h"
#endif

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

static volatile uint8_t *blk;   /* the 68k's state */
static uint8_t *pix;            /* the converted pixels */
static uint32_t pix_bytes;
static uint32_t *fb;            /* the renderer's own ARGB picture */
static uint32_t fb_w, fb_h;
#ifndef AW_FRACTAL
static struct HQState st;
static struct Viz viz;
static int lit[64], peakrow[64];
static short scope[256];
static unsigned char cols[27];
#endif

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

#ifdef AW_FRACTAL
typedef uint32_t ULONG; typedef int32_t LONG; typedef uint16_t UWORD; typedef int16_t WORD; typedef uint8_t UBYTE;
#define GW_MAX 640
#define GH_MAX 480
#include "../tools/fractal.h"
#define FC_NAME calc_line
#define FC_FLOAT
#include "../tools/fractalcalc.h"

static UWORD *grid;
static ULONG *answer;

/* the whole picture: worked out, coloured and in the screen's format */
static uint32_t draw(void)
{
    volatile uint8_t *h = blk + AWA_STATE_OFF;
    const volatile uint8_t *d = blk + AWA_HQ_OFF;
    uint32_t w = rd(h, AWA_H_W), ht = rd(h, AWA_H_H), fmt = rd(h, AWA_H_PIXFMT), bpp = rd(h, AWA_H_BPP), i;
    uint32_t type = rd(d, AWF_TYPE), gw = rd(d, AWF_GW), gh = rd(d, AWF_GH), turns = rd(d, AWF_TURNS), sym = rd(d, AWF_SYM);
    static ULONG lut[NLUT];
    static const struct FType *tables_for;
    struct FJob job;
    struct Frac f;

    if (rd(d, AWF_MAGIC) != AWF_VERSION || type >= (uint32_t)NTYPES || gw < 8 || gw > GW_MAX || gh < 8 || gh > GH_MAX ||
        ((gw | gh) & 1u) || turns < 2 || turns > TURNS_MAX) return 1;
    if (!w || !ht || w > 4096u || ht > 4096u || bpp < 2u || bpp > 4u || w * ht * bpp > pix_bytes) return 3;
    if (!grid) grid = (UWORD *)malloc(GW_MAX * GH_MAX * 2u);
    if (!answer) answer = (ULONG *)malloc(GW_MAX * GH_MAX * 6u);
    if (w != fb_w || ht != fb_h) {
        free(fb);
        fb = (uint32_t *)malloc(w * ht * 4u);
        fb_w = fb ? w : 0;
        fb_h = fb ? ht : 0;
    }
    if (!grid || !answer || !fb) return 2;
    for (i = 0; i < FJOB_LONGS; i++) ((ULONG *)&job)[i] = rd(d, AWF_JOB + (int)i);
    if (job.points + 2 != gw || job.lines + 2 != (sym ? gh / 2 : gh) || job.turns + 2 != turns) return 1;
    for (i = 0; i < NLUT; i++) lut[i] = rd(d, AWF_LUT + (int)i);
    if (tables_for != &ftype[type]) { tables_for = &ftype[type]; make_tables(tables_for); }

    for (i = 0; i < job.lines + 2; i++) calc_line(&job, (int)i, answer + i * (gw + gw / 2));
    take_grid(grid, answer, (int)gw, (int)gh, (int)turns, ftype[type].kernel, (int)sym);
    f.was = f.now = grid;
    f.gw = (int)gw;
    f.gh = (int)gh;
    draw_pixels(&f, 256, 4096, 0, 0, (int)w, (int)ht, 1, lut, fb, 0, 0, (int)w);

    for (i = 0; i < ht; i++) convert(pix + i * w * bpp, fb + i * w, w, fmt);
    aar_publish(pix, (uint64_t)ht * w * bpp);
    wr(h, AWA_H_PITCH, w * bpp);
    wr(h, AWA_H_BOX, 0);
    wr(h, AWA_H_BOX2, (w << 16) | ht);
    wr(h, AWA_H_RECTS, 0);
    wr(h, AWA_H_RECTS + 1, (w << 16) | ht);
    wr(h, AWA_H_NRECTS, 1);
    return 0;
}
#else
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
        w * ht * bpp > pix_bytes)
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
    st.perf = (has & 128u) ? (const char *)(blk + AWA_TXT_OFF + 768) : 0;
    st.w = (int)w; st.h = (int)ht;
    if (force) st.force_full = 1;

    if (!hq_render(&st, fb)) return 2;

    nrect = 0;
    add_rect(st.dirty_x, st.dirty_y, st.dirty_w, st.dirty_h);
    add_rect(st.dirty2_x, st.dirty2_y, st.dirty2_w, st.dirty2_h);
    for (i = 0; i < (uint32_t)st.nrects; i++) add_rect(st.rects[i].x, st.rects[i].y, st.rects[i].w, st.rects[i].h);

    /* one box around what changed, converted into the screen's format */
    {
        uint32_t k, n = 0, x0 = w, y0 = ht, x1 = 0, y1 = 0, bw, bh, pitch, row;
        for (k = 0; k < (uint32_t)nrect; k++) {
            uint32_t x = rect[k][0], y = rect[k][1], rw = rect[k][2], rh = rect[k][3];
            if (x >= w || y >= ht) continue;
            if (x + rw > w) rw = w - x;
            if (y + rh > ht) rh = ht - y;
            if (x < x0) x0 = x;
            if (y < y0) y0 = y;
            if (x + rw > x1) x1 = x + rw;
            if (y + rh > y1) y1 = y + rh;
            wr(h, AWA_H_RECTS + (int)n * 2, (x << 16) | y);
            wr(h, AWA_H_RECTS + (int)n * 2 + 1, (rw << 16) | rh);
            n++;
        }
        if (!n) x0 = y0 = 0;
        bw = x1 - x0; bh = y1 - y0; pitch = bw * bpp;
        for (row = 0; row < bh; row++) convert(pix + row * pitch, fb + (y0 + row) * w + x0, bw, fmt);
        if (n) aar_publish(pix, (uint64_t)bh * pitch);
        wr(h, AWA_H_PITCH, pitch);
        wr(h, AWA_H_BOX, (x0 << 16) | y0);
        wr(h, AWA_H_BOX2, (bw << 16) | bh);
        wr(h, AWA_H_NRECTS, n);
    }
    return 0;
}
#endif

static void send(uint32_t tag, uint32_t a, uint32_t b)
{
    uint8_t m[AAR_MSG_BYTES];
    memset(m, 0, sizeof(m));
    put_be32(m, tag);
    put_be32(m + 4, a);
    put_be32(m + 8, b);
    while (aar_msg_send(m) == AAR_E_BUSY && !aar_should_stop()) aar_sleep_us(500u);
}

/* a shared block for the 68k, named in HELO (0 bytes: no memory) */
static void *new_block(uint32_t bytes, uint32_t *got)
{
    aar_shared s;
    memset(&s, 0, sizeof(s));
    if (aar_shared_alloc(bytes, 4096u, 0u, &s) != AAR_OK) memset(&s, 0, sizeof(s));
    *got = (uint32_t)s.bytes;
    send(AWA_HELO, s.haddr, *got);
    return s.ptr;
}

/* bigger pixels, in whole MiB; the 68k no longer uses the old ones */
static void new_pixels(uint32_t bytes)
{
    if (pix) aar_shared_free(pix);
    pix = (uint8_t *)new_block((bytes + 0xfffffu) & ~0xfffffu, &pix_bytes);
}

int aar_main(int argc, char **argv)
{
    (void)*(volatile const char *)version;     /* keep the version string in the file */
    uint8_t m[AAR_MSG_BYTES];
    uint32_t got;
    (void)argc; (void)argv;

    blk = (volatile uint8_t *)new_block(AWA_STATE_BYTES, &got);
    if (!blk) return 0;
    for (;;) {
        int w = aar_msg_wait(2000000u);
        if (w == AAR_E_TIMEDOUT) continue;
        if (w != AAR_OK) return 0;          /* asked to stop */
        while (aar_msg_poll(m) == 1) {
            uint32_t tag = get_be32(m), seq = get_be32(m + 4), r;
            if (tag == AWA_QUIT) return 0;
            if (tag == AWA_SIZE) { new_pixels(seq); continue; }
            if (tag != AWA_DRAW) continue;
            aar_acquire((const void *)blk, (uint64_t)AWA_STATE_BYTES);
            r = draw();
            wr(blk, AWA_H_STATUS, r);
            wr(blk, AWA_H_DONE, seq);
            aar_publish((const void *)blk, (uint64_t)AWA_STATE_BYTES);
            send(AWA_DONE, seq, r);
        }
    }
}
