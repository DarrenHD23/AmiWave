/*
 * AmiWave PowerPC module - the smooth renderer (hqrender.c, rgbgfx.c,
 * viz.c) running on the PowerPC.
 *
 * The GUI loads its own copy of the module, gives it a heap once, then
 * calls RENDER with a pointer to the same struct HQState the 68k renderer
 * takes. The PPC draws into the 68k's pixel buffer and fills in the dirty
 * rectangles; the 68k then copies them to the screen.
 */
#include <stddef.h>
#include "awppc.h"
#include "hqrender.h"
#include "viz.h"

#define HIDDEN __attribute__((visibility("hidden")))

void *memset(void *, int, size_t);

/* ---- a small first-fit heap with coalescing ------------------------------ */

struct HBlk {
    unsigned long size;            /* whole block, header included; low bit: in use */
    unsigned long pad[3];          /* 16-byte headers keep payloads 16-aligned */
};

static unsigned char *heap_base;
static unsigned long heap_size;

static void heap_init(void *base, unsigned long size)
{
    struct HBlk *b;
    heap_base = (unsigned char *)(((unsigned long)base + 15) & ~15UL);
    heap_size = (size - (heap_base - (unsigned char *)base)) & ~15UL;
    b = (struct HBlk *)heap_base;
    b->size = heap_size;
}

HIDDEN void *malloc(size_t n)
{
    unsigned char *p = heap_base, *end = heap_base + heap_size;
    unsigned long need = (n + sizeof(struct HBlk) + 15) & ~15UL;
    if (!heap_base) return 0;
    while (p < end) {
        struct HBlk *b = (struct HBlk *)p;
        unsigned long sz = b->size & ~1UL;
        if (!(b->size & 1)) {
            /* join the free blocks that follow */
            while (p + sz < end && !(((struct HBlk *)(p + sz))->size & 1))
                sz += ((struct HBlk *)(p + sz))->size;
            b->size = sz;
            if (sz >= need) {
                if (sz - need >= 64) {
                    struct HBlk *rest = (struct HBlk *)(p + need);
                    rest->size = sz - need;
                    sz = need;
                }
                b->size = sz | 1;
                return p + sizeof(struct HBlk);
            }
        }
        if (!sz) break;
        p += sz;
    }
    return 0;
}

HIDDEN void *calloc(size_t n, size_t s)
{
    void *p = malloc(n * s);
    if (p) memset(p, 0, n * s);
    return p;
}

HIDDEN void free(void *ptr)
{
    if (ptr) ((struct HBlk *)((unsigned char *)ptr - sizeof(struct HBlk)))->size &= ~1UL;
}

HIDDEN size_t strlen(const char *s)
{
    const char *p = s;
    while (*p) p++;
    return p - s;
}

/* ---- commands --------------------------------------------------------------- */

HIDDEN void aw_dc_flush(const void *p, unsigned long len);

HIDDEN long aw_gfx_main(struct AWPPCJob *j)
{
    switch (j->cmd) {
    case AWPPC_CMD_LAYOUT:
        j->pad[0] = sizeof(struct HQState);
        j->pad[1] = offsetof(struct HQState, btn);
        j->pad[2] = offsetof(struct HQState, mode_icon);
        j->pad[3] = sizeof(struct Viz);
        j->pad[4] = offsetof(struct Viz, parts);
        j->pad[5] = offsetof(struct Viz, rnd);
        return AWPPC_OK;
    case AWPPC_CMD_GFX_INIT:
        if (!j->heap || j->heap_size < 65536) return AWPPC_ERR_HEAP;
        hq_free();
        heap_init((void *)j->heap, j->heap_size);
        return AWPPC_OK;
    case AWPPC_CMD_GFX_FREE:
        hq_free();
        return AWPPC_OK;
    case AWPPC_CMD_GFX_RENDER: {
        struct HQState *s = (struct HQState *)j->in;
        int ok;
        if (!heap_base) return AWPPC_ERR_CMD;
        aw_dc_flush(s, j->in_len);                  /* the state the 68k copied */
        ok = hq_render(s, (uint32_t *)j->out);
        /* (the picture is in Amiga memory: not flushed - on the Sonnet the
           PPC can't, and doesn't cache it) */
        aw_dc_flush(s, j->in_len);                  /* what changed, for the 68k */
        return ok ? AWPPC_OK : AWPPC_ERR_HEAP;
    }
    }
    return AWPPC_ERR_CMD;
}
