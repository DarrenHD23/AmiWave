/*
 * AmiWave - PowerPC (WarpOS) MP3 decoder backend, 68k side
 *
 * Loads the PowerPC module (AmiWave.ppc, built from ppc/) into memory,
 * relocates it, and calls it through powerpc.library/RunPPC. WarpOS does
 * the cache management for RunPPC; we only make sure every shared block
 * is 32-byte aligned (AllocVec32) so no cache line is shared with other
 * data, and invalidate the PPC instruction cache once after loading.
 */
#include "platform.h"
#include <exec/types.h>
#include <proto/exec.h>
#include "shared.h"
#include "ppcdecoder.h"

#ifndef AW_NO_PPC

#include <exec/types.h>
#include <exec/memory.h>
#include <exec/execbase.h>
#include <dos/dos.h>
#include <proto/exec.h>
#include <proto/dos.h>

#include <string.h>

#include "ppcdecoder.h"
#include "shared.h"

#define MODULE_FILE  "PROGDIR:AmiWave.ppc"
#define PPC_STACK    (64 * 1024)
#define PPC_HEAP     (128 * 1024)

/* powerpc/powerpc.h (WarpOS) */
struct AWPPCArgs {
    APTR  PP_Code;
    LONG  PP_Offset;
    ULONG PP_Flags;
    APTR  PP_Stack;
    ULONG PP_StackSize;
    ULONG PP_Regs[15];
    double PP_FRegs[8];
};
#define PPERR_SUCCESS     0
#define PPF_ASYNC         1        /* RunPPC returns at once; WaitForPPC later */
#define CACHE_ICACHEINV   10
#define LVO_SETCACHE_PPC  (-510)   /* PPC-side SetCache, called via RunPPC */

/* ---- powerpc.library 68k calls (no proto headers needed) --------------- */

static LONG RunPPC(struct Library *base, struct AWPPCArgs *pa)
{
    register LONG d0 __asm("d0");
    register struct Library *a6 __asm("a6") = base;
    register struct AWPPCArgs *a0 __asm("a0") = pa;
    __asm volatile ("jsr a6@(-30:W)"
                    : "=r"(d0), "+r"(a0)
                    : "r"(a6)
                    : "d1", "a1", "fp0", "fp1", "cc", "memory");
    return d0;
}

static LONG WaitForPPC(struct Library *base, struct AWPPCArgs *pa)
{
    register LONG d0 __asm("d0");
    register struct Library *a6 __asm("a6") = base;
    register struct AWPPCArgs *a0 __asm("a0") = pa;
    __asm volatile ("jsr a6@(-36:W)"
                    : "=r"(d0), "+r"(a0)
                    : "r"(a6)
                    : "d1", "a1", "fp0", "fp1", "cc", "memory");
    return d0;
}

static APTR AllocVec32(struct Library *base, ULONG size, ULONG flags)
{
    register APTR d0 __asm("d0");
    register ULONG sz __asm("d0") = size;
    register ULONG fl __asm("d1") = flags;
    register struct Library *a6 __asm("a6") = base;
    __asm volatile ("jsr a6@(-54:W)"
                    : "=r"(d0), "+r"(fl)
                    : "0"(sz), "r"(a6)
                    : "a0", "a1", "fp0", "fp1", "cc", "memory");
    return d0;
}

static void FreeVec32(struct Library *base, APTR mem)
{
    register APTR a1 __asm("a1") = mem;
    register struct Library *a6 __asm("a6") = base;
    __asm volatile ("jsr a6@(-60:W)"
                    : "+r"(a1)
                    : "r"(a6)
                    : "d0", "d1", "a0", "fp0", "fp1", "cc", "memory");
}

/* ------------------------------------------------------------------------ */

static LONG call(struct PPCDecoder *d)
{
    struct AWPPCArgs pa;
    memset(&pa, 0, sizeof(pa));
    pa.PP_Code = (APTR)d->entry;
    pa.PP_Regs[0] = (ULONG)d->job;          /* r3 */
    CacheClearU();
    if (RunPPC(d->base, &pa) != PPERR_SUCCESS) return AWPPC_ERR_CMD;
    return d->job->status;
}

static BOOL load_module(struct PPCDecoder *d, char *err)
{
    struct AWPPCFileHeader h;
    ULONG *rel = NULL, i;
    BPTR fh;
    BOOL ok = FALSE;

    fh = Open((STRPTR)MODULE_FILE, MODE_OLDFILE);
    if (!fh) {
        aw_strlcpy(err, "AmiWave.ppc is missing", 128);
        return FALSE;
    }
    if (Read(fh, &h, sizeof(h)) != sizeof(h) || h.magic != AWPPC_MAGIC ||
        h.version != AWPPC_VERSION || h.image_size > h.mem_size || h.mem_size > 4 * 1024 * 1024 ||
        h.entry >= h.image_size || h.nrelocs > 100000) {
        aw_strlcpy(err, "AmiWave.ppc is damaged or the wrong version", 128);
        goto out;
    }
    rel = AllocVec(h.nrelocs * 8 + 8, MEMF_ANY);
    d->module = AllocVec32(d->base, h.mem_size, MEMF_PUBLIC | MEMF_CLEAR);
    if (!rel || !d->module) {
        aw_strlcpy(err, "Not enough memory for the PPC decoder", 128);
        goto out;
    }
    if (Read(fh, rel, h.nrelocs * 8) != (LONG)(h.nrelocs * 8) ||
        Read(fh, d->module, h.image_size) != (LONG)h.image_size) {
        aw_strlcpy(err, "Can't read AmiWave.ppc", 128);
        goto out;
    }
    for (i = 0; i < h.nrelocs; i++) {
        ULONG off = rel[i * 2], add = rel[i * 2 + 1];
        if (off + 4 > h.mem_size || (off & 3)) {
            aw_strlcpy(err, "AmiWave.ppc has a bad relocation", 128);
            goto out;
        }
        *(ULONG *)(d->module + off) = (ULONG)d->module + add;
    }
    d->entry = (ULONG)d->module + h.entry;
    CacheClearU();
    ok = TRUE;

out:
    if (rel) FreeVec(rel);
    Close(fh);
    return ok;
}

static void icache_invalidate(struct PPCDecoder *d)
{
    struct AWPPCArgs pa;
    memset(&pa, 0, sizeof(pa));
    pa.PP_Code = d->base;
    pa.PP_Offset = LVO_SETCACHE_PPC;
    pa.PP_Regs[0] = (ULONG)d->base;        /* r3: library base   */
    pa.PP_Regs[1] = CACHE_ICACHEINV;       /* r4: what to do     */
    pa.PP_Regs[8] = 0;                     /* r5: start (0: all) */
    pa.PP_Regs[9] = 0;                     /* r6: length         */
    RunPPC(d->base, &pa);
}

struct PPCDecoder *ppcdec_open(char *err)
{
    struct PPCDecoder *d;
    LONG st;

    d = AllocVec(sizeof(*d), MEMF_ANY | MEMF_CLEAR);
    if (!d) {
        aw_strlcpy(err, "Out of memory", 128);
        return NULL;
    }
    d->base = OpenLibrary((STRPTR)"powerpc.library", 14);
    if (!d->base) {
        aw_strlcpy(err, "No WarpOS (powerpc.library 14+)", 128);
        FreeVec(d);
        return NULL;
    }
    if (!load_module(d, err)) {
        ppcdec_close(d);
        return NULL;
    }
    d->job = AllocVec32(d->base, sizeof(struct AWPPCJob), MEMF_PUBLIC | MEMF_CLEAR);
    d->stack = AllocVec32(d->base, PPC_STACK, MEMF_PUBLIC);
    d->heap = AllocVec32(d->base, PPC_HEAP, MEMF_PUBLIC | MEMF_CLEAR);
    d->staging = AllocVec32(d->base, PPC_STAGING, MEMF_PUBLIC);
    d->pcm = AllocVec32(d->base, PPC_PCM_FRAMES * 4, MEMF_PUBLIC);
    if (!d->job || !d->stack || !d->heap || !d->staging || !d->pcm) {
        aw_strlcpy(err, "Not enough memory for the PPC decoder", 128);
        ppcdec_close(d);
        return NULL;
    }

    icache_invalidate(d);

    d->job->stack_top = (ULONG)d->stack + PPC_STACK - 64;
    d->job->heap = (ULONG)d->heap;
    d->job->heap_size = PPC_HEAP;
    d->job->cmd = AWPPC_CMD_INIT;
    st = call(d);
    if (st != AWPPC_OK || d->job->version != AWPPC_VERSION) {
        aw_strlcpy(err, st == AWPPC_ERR_HEAP ? "PPC decoder needs more memory"
                                              : "PPC decoder did not start", 128);
        ppcdec_close(d);
        return NULL;
    }
    return d;
}

void ppcdec_close(struct PPCDecoder *d)
{
    if (!d) return;
    if (d->base) {
        if (d->staging) FreeVec32(d->base, d->staging);
        if (d->pcm) FreeVec32(d->base, d->pcm);
        if (d->heap) FreeVec32(d->base, d->heap);
        if (d->stack) FreeVec32(d->base, d->stack);
        if (d->job) FreeVec32(d->base, d->job);
        if (d->module) FreeVec32(d->base, d->module);
        CloseLibrary(d->base);
    }
    FreeVec(d);
}

LONG ppcdec_reset(struct PPCDecoder *d)
{
    d->job->cmd = AWPPC_CMD_RESET;
    return call(d);
}

LONG ppcdec_decode(struct PPCDecoder *d, const UBYTE *in, ULONG in_len, BOOL eof,
                   WORD *out, ULONG out_max)
{
    struct AWPPCJob *j = d->job;
    LONG st;
    j->cmd = AWPPC_CMD_DECODE;
    j->in = (ULONG)in;
    j->in_len = in_len;
    j->eof = eof ? 1 : 0;
    j->out = (ULONG)d->pcm;
    j->out_max = out_max < PPC_PCM_FRAMES ? out_max : PPC_PCM_FRAMES;
    st = call(d);
    if (j->out_frames) {
        if (j->out_frames > j->out_max) j->out_frames = j->out_max;
        /* drop what the 68k's cache holds of the PPC's buffer, then copy */
        CacheClearE(d->pcm, j->out_frames * 4, CACRF_ClearD);
        CopyMem(d->pcm, out, j->out_frames * 4);
    }
    return st;
}

/* ---- drawing on the PowerPC --------------------------------------------- */

#include <stddef.h>
#include "hqrender.h"
#include "viz.h"
#include "vis.h"

/* Everything the PPC reads while it draws is copied into memory of its
   own, so the 68k can go on changing its state (and freeing strings)
   while a frame is being drawn in the background. */
#define GFX_TEXT 256
struct GfxCopy {
    struct HQState st;
    struct Viz viz;
    int lit[VIS_MAX_BARS], peakrow[VIS_MAX_BARS];
    short scope[256];
    char title[GFX_TEXT], artist[GFX_TEXT], status[GFX_TEXT], perf[GFX_TEXT];
};

struct PPCGfx {
    struct PPCDecoder d;            /* module, job, stack (no decoder heap) */
    struct GfxCopy *st;             /* the copy, in PPC-friendly memory */
    UBYTE *gheap;
    ULONG gheap_size;
    struct AWPPCArgs pa;            /* lives as long as an async frame */
    BOOL busy;
    /* SonnetLibrary: the PowerPC draws into its own memory (pic) and the
       68k copies what changed into the window's picture (px) */
    BOOL sonnet;
    ULONG *pic, *px;
    ULONG pic_bytes;
    /* how busy drawing keeps the PowerPC, by its own clock */
    ULONG tb_busy, tb_first, tb_last;
    int tb_frames;
    UWORD busy_pm;                  /* tenths of a percent, last second or so */
};

/* the PowerPC's share spent drawing, in tenths of a percent */
int ppcgfx_busy_pm(struct PPCGfx *g)
{
    return g ? g->busy_pm : 0;
}

static void gfx_wait(struct PPCGfx *g)
{
    if (!g->busy) return;
    WaitForPPC(g->d.base, &g->pa);
    g->busy = FALSE;
    CacheClearU();                  /* drop what the 68k holds of the pixels */
}

void ppcgfx_close(struct PPCGfx *g)
{
    if (!g) return;
    if (g->d.base) {
        gfx_wait(g);
        if (g->st) FreeVec32(g->d.base, g->st);
        if (g->gheap) FreeVec32(g->d.base, g->gheap);
        if (g->pic) FreeVec32(g->d.base, g->pic);
        if (g->d.stack) FreeVec32(g->d.base, g->d.stack);
        if (g->d.job) FreeVec32(g->d.base, g->d.job);
        if (g->d.module) FreeVec32(g->d.base, g->d.module);
        CloseLibrary(g->d.base);
    }
    FreeVec(g);
}

struct PPCGfx *ppcgfx_open(ULONG max_pixels, char *err)
{
    struct PPCGfx *g = AllocVec(sizeof(*g), MEMF_ANY | MEMF_CLEAR);
    struct AWPPCJob *j;
    if (!g) { aw_strlcpy(err, "Out of memory", 128); return NULL; }
    g->d.base = OpenLibrary((STRPTR)"powerpc.library", 14);
    if (!g->d.base) {
        aw_strlcpy(err, "No WarpOS (powerpc.library 14+)", 128);
        FreeVec(g);
        return NULL;
    }
    /* SonnetLibrary (powerpc.library 17, for PCI cards like the Sonnet):
       its PowerPC reaches Amiga memory only through a slow emulation, so it
       draws into a picture in its own memory and the 68k copies from it */
    g->sonnet = g->d.base->lib_Version >= 17;
    /* ...but tried on a Sonnet G3 in an A4000 it cost the 68k more than
       drawing itself (11-14 fps, 70% CPU against 24 fps, 50%): reading the
       picture back over PCI is too slow. So the 68k draws there. */
    if (g->sonnet) {
        aw_strlcpy(err, "SonnetLibrary - the 68k draws faster", 128);
        CloseLibrary(g->d.base);
        g->d.base = NULL;
        FreeVec(g);
        return NULL;
    }
    if (!load_module(&g->d, err)) { ppcgfx_close(g); return NULL; }
    /* background and overlay buffers, plus room for fonts and the rest */
    g->gheap_size = max_pixels * 8 + 3 * 1024 * 1024;
    g->d.job = AllocVec32(g->d.base, sizeof(struct AWPPCJob), MEMF_PUBLIC | MEMF_CLEAR);
    g->d.stack = AllocVec32(g->d.base, PPC_STACK, MEMF_PUBLIC);
    g->st = AllocVec32(g->d.base, sizeof(struct GfxCopy), MEMF_PUBLIC | MEMF_CLEAR);
    g->gheap = AllocVec32(g->d.base, g->gheap_size, MEMF_PUBLIC);
    if (g->sonnet) {
        g->pic_bytes = max_pixels * 4;
        g->pic = AllocVec32(g->d.base, g->pic_bytes, MEMF_PUBLIC | MEMF_CLEAR);
    }
    if (!g->d.job || !g->d.stack || !g->st || !g->gheap || (g->sonnet && !g->pic)) {
        aw_strlcpy(err, "Not enough memory to draw on the PPC", 128);
        ppcgfx_close(g);
        return NULL;
    }
    icache_invalidate(&g->d);
    j = g->d.job;
    j->stack_top = (ULONG)g->d.stack + PPC_STACK - 64;

    /* both compilers must agree on the shared structures */
    j->cmd = AWPPC_CMD_LAYOUT;
    if (call(&g->d) != AWPPC_OK || j->version != AWPPC_VERSION ||
        j->pad[0] != sizeof(struct HQState) || j->pad[1] != offsetof(struct HQState, btn) ||
        j->pad[2] != offsetof(struct HQState, mode_icon) || j->pad[3] != sizeof(struct Viz) ||
        j->pad[4] != offsetof(struct Viz, parts) || j->pad[5] != offsetof(struct Viz, rnd)) {
        aw_strlcpy(err, "AmiWave.ppc doesn't match this AmiWave", 128);
        ppcgfx_close(g);
        return NULL;
    }
    j->cmd = AWPPC_CMD_GFX_INIT;
    j->heap = (ULONG)g->gheap;
    j->heap_size = g->gheap_size;
    if (call(&g->d) != AWPPC_OK) {
        aw_strlcpy(err, "PPC drawing did not start", 128);
        ppcgfx_close(g);
        return NULL;
    }
    return g;
}

static const char *copy_text(char *d, const char *s)
{
    if (!s) return NULL;
    aw_strlcpy(d, s, GFX_TEXT);
    return d;
}

BOOL ppcgfx_start(struct PPCGfx *g, const struct HQState *st, ULONG *px)
{
    struct AWPPCJob *j = g->d.job;
    struct GfxCopy *c = g->st;
    int n = st->cols < VIS_MAX_BARS ? st->cols : VIS_MAX_BARS;
    gfx_wait(g);
    c->st = *st;
    if (st->lit) { CopyMem((APTR)st->lit, c->lit, n * sizeof(int)); c->st.lit = c->lit; }
    if (st->peakrow) { CopyMem((APTR)st->peakrow, c->peakrow, n * sizeof(int)); c->st.peakrow = c->peakrow; }
    if (st->scope) { CopyMem((APTR)st->scope, c->scope, sizeof(c->scope)); c->st.scope = c->scope; }
    if (st->viz) { c->viz = *st->viz; c->st.viz = &c->viz; }
    c->st.title = copy_text(c->title, st->title);
    c->st.artist = copy_text(c->artist, st->artist);
    c->st.status = copy_text(c->status, st->status);
    c->st.perf = copy_text(c->perf, st->perf);
    j->cmd = AWPPC_CMD_GFX_RENDER;
    j->in = (ULONG)&c->st;
    j->in_len = sizeof(*c);          /* for the PPC to drop from its cache */
    j->out = (ULONG)(g->sonnet ? g->pic : px);
    j->out_max = g->sonnet;          /* 1: flush the changed parts of out */
    g->px = px;
    j->status = AWPPC_ERR_CMD;
    memset(&g->pa, 0, sizeof(g->pa));
    g->pa.PP_Code = (APTR)g->d.entry;
    g->pa.PP_Regs[0] = (ULONG)j;
    g->pa.PP_Flags = PPF_ASYNC;
    CacheClearU();                       /* push the 68k's writes first */
    if (RunPPC(g->d.base, &g->pa) != PPERR_SUCCESS) return FALSE;
    g->busy = TRUE;
    return TRUE;
}

BOOL ppcgfx_busy(struct PPCGfx *g) { return g && g->busy; }

BOOL ppcgfx_finish(struct PPCGfx *g, struct HQState *st)
{
    struct HQState *s = &g->st->st;
    if (!g->busy) return FALSE;
    gfx_wait(g);
    {
        ULONG a = g->d.job->pad[4], b = g->d.job->pad[5];
        if (!g->tb_frames) g->tb_first = a;
        g->tb_busy += b - a;
        g->tb_last = b;
        if (++g->tb_frames >= 25) {
            ULONG span = g->tb_last - g->tb_first;
            ULONG pm = span ? (ULONG)((unsigned long long)g->tb_busy * 1000 / span) : 0;
            g->busy_pm = (UWORD)(pm > 1000 ? 1000 : pm);
            g->tb_busy = 0;
            g->tb_frames = 0;
        }
    }
    st->dirty_x = s->dirty_x; st->dirty_y = s->dirty_y;
    st->dirty_w = s->dirty_w; st->dirty_h = s->dirty_h;
    st->dirty2_x = s->dirty2_x; st->dirty2_y = s->dirty2_y;
    st->dirty2_w = s->dirty2_w; st->dirty2_h = s->dirty2_h;
    st->nrects = s->nrects > HQ_MAX_RECTS ? HQ_MAX_RECTS : s->nrects;
    if (st->nrects > 0) CopyMem(s->rects, st->rects, st->nrects * sizeof(s->rects[0]));
    if (g->d.job->status != AWPPC_OK) return FALSE;
    if (g->sonnet) {
        /* bring what changed from the card's memory into the window's picture */
        int i, n = 0;
        short r[HQ_MAX_RECTS + 2][4];
        if (s->dirty_w > 0 && s->dirty_h > 0) { r[n][0] = s->dirty_x; r[n][1] = s->dirty_y; r[n][2] = s->dirty_w; r[n][3] = s->dirty_h; n++; }
        if (s->dirty2_w > 0 && s->dirty2_h > 0) { r[n][0] = s->dirty2_x; r[n][1] = s->dirty2_y; r[n][2] = s->dirty2_w; r[n][3] = s->dirty2_h; n++; }
        for (i = 0; i < st->nrects; i++) { r[n][0] = s->rects[i].x; r[n][1] = s->rects[i].y; r[n][2] = s->rects[i].w; r[n][3] = s->rects[i].h; n++; }
        for (i = 0; i < n; i++) {
            int x = r[i][0], y = r[i][1], w = r[i][2], h = r[i][3], yy;
            if (x < 0) { w += x; x = 0; }
            if (y < 0) { h += y; y = 0; }
            if (x + w > s->w) w = s->w - x;
            if (y + h > s->h) h = s->h - y;
            if (w <= 0 || h <= 0 || (ULONG)(y + h) * s->w * 4 > g->pic_bytes) continue;
            for (yy = y; yy < y + h; yy++)
                CopyMem(g->pic + yy * s->w + x, g->px + yy * s->w + x, (ULONG)w * 4);
        }
    }
    return TRUE;
}

BOOL ppcgfx_render(struct PPCGfx *g, struct HQState *st, ULONG *px)
{
    return ppcgfx_start(g, st, px) && ppcgfx_finish(g, st);
}

void ppcgfx_free(struct PPCGfx *g)
{
    if (!g) return;
    gfx_wait(g);
    g->d.job->cmd = AWPPC_CMD_GFX_FREE;
    call(&g->d);
}

#else  /* AW_NO_PPC: this build decodes natively */

struct PPCDecoder *ppcdec_open(char *err)
{
    aw_strlcpy(err, "not in this build", 128);
    return NULL;
}
void ppcdec_close(struct PPCDecoder *d) { (void)d; }
LONG ppcdec_reset(struct PPCDecoder *d) { (void)d; return -1; }
LONG ppcdec_decode(struct PPCDecoder *d, const UBYTE *in, ULONG in_len, BOOL eof, WORD *out, ULONG out_max)
{
    (void)d; (void)in; (void)in_len; (void)eof; (void)out; (void)out_max;
    return -1;
}
struct PPCGfx *ppcgfx_open(ULONG max_pixels, char *err)
{
    (void)max_pixels;
    aw_strlcpy(err, "not in this build", 128);
    return NULL;
}
void ppcgfx_close(struct PPCGfx *g) { (void)g; }
BOOL ppcgfx_render(struct PPCGfx *g, struct HQState *st, ULONG *px) { (void)g; (void)st; (void)px; return FALSE; }
BOOL ppcgfx_start(struct PPCGfx *g, const struct HQState *st, ULONG *px) { (void)g; (void)st; (void)px; return FALSE; }
BOOL ppcgfx_busy(struct PPCGfx *g) { (void)g; return FALSE; }
BOOL ppcgfx_finish(struct PPCGfx *g, struct HQState *st) { (void)g; (void)st; return FALSE; }
int ppcgfx_busy_pm(struct PPCGfx *g) { (void)g; return 0; }
void ppcgfx_free(struct PPCGfx *g) { (void)g; }
#endif
