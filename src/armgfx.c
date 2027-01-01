/*
 * AmiWave - the smooth renderer on the ZZ9000's ARM (see awarm.h).
 *
 * aar.library (BlitterStudio's AAR client, MIT headers) loads
 * PROGDIR:AmiWave.arm onto the card's second core. Each frame the 68k
 * writes the renderer's state into a block of card memory the app shares,
 * the app draws and converts what changed into the screen's pixel format
 * in a second block, and the card itself copies that into the screen bitmap
 * (the "card-local copy" aar-run uses): no pixels cross the Zorro bus.
 */
#include "platform.h"
#include <exec/types.h>
#include <string.h>
#include "armgfx.h"

#if defined(__mc68000__) && defined(AW_HAVE_AAR)

#include <exec/memory.h>
#include <dos/dos.h>
#include <graphics/gfx.h>
#include <graphics/layers.h>
#include <proto/exec.h>
#include <proto/dos.h>
#include <proto/aar.h>
#include <libraries/aar_zz9000.h>
#include "awarm.h"
#include "viz.h"
#include "shared.h"

struct Library *AARBase = NULL;
extern struct Library *CyberGfxBase;

struct ARMGfx {
    AARHandle *h;
    struct AARSharedMap map, pixmap;        /* the state, the pixels */
    volatile UBYTE *blk;
    const UBYTE *pix;
    aar_client_ext_zz9000 *ext;
    ULONG seq, pending;
    ULONG fmt, bpp;
    BOOL copy_ok;
    struct Library *p96, *layers;
};

/* ---- small helpers: CyberGraphX, Picasso96, layers ---------------------- */

#define CYBRMATTR_PIXFMT  0x80000004UL
#define CYBRMATTR_BPPIX   0x80000002UL
#define LBMI_BYTESPERROW  0x84001006UL
#define LBMI_BASEADDRESS  0x84001007UL
#define P96BMA_BOARDMEMBASE 10

static ULONG cgx_attr(struct BitMap *bm, ULONG a)
{
    register ULONG d0 __asm("d0") = a;
    register struct BitMap *a0 __asm("a0") = bm;
    register struct Library *a6 __asm("a6") = CyberGfxBase;
    __asm volatile ("jsr a6@(-96:W)" : "+r"(d0), "+r"(a0) : "r"(a6) : "d1", "a1", "cc", "memory");
    return d0;
}
static APTR cgx_lock(struct BitMap *bm, struct TagItem *t)
{
    register APTR d0 __asm("d0");
    register struct BitMap *a0 __asm("a0") = bm;
    register struct TagItem *a1 __asm("a1") = t;
    register struct Library *a6 __asm("a6") = CyberGfxBase;
    __asm volatile ("jsr a6@(-168:W)" : "=r"(d0), "+r"(a0), "+r"(a1) : "r"(a6) : "d1", "cc", "memory");
    return d0;
}
static void cgx_unlock(APTR h)
{
    register APTR a0 __asm("a0") = h;
    register struct Library *a6 __asm("a6") = CyberGfxBase;
    __asm volatile ("jsr a6@(-174:W)" : "+r"(a0) : "r"(a6) : "d0", "d1", "a1", "cc", "memory");
}
static ULONG p96_attr(struct Library *base, struct BitMap *bm, ULONG a)
{
    register ULONG d0 __asm("d0") = a;
    register struct BitMap *a0 __asm("a0") = bm;
    register struct Library *a6 __asm("a6") = base;
    __asm volatile ("jsr a6@(-42:W)" : "+r"(d0), "+r"(a0) : "r"(a6) : "d1", "a1", "cc", "memory");
    return d0;
}
static void lock_layer(struct Library *base, struct Layer *l)
{
    register APTR a0 __asm("a0") = 0;
    register struct Layer *a1 __asm("a1") = l;
    register struct Library *a6 __asm("a6") = base;
    __asm volatile ("jsr a6@(-96:W)" : "+r"(a0), "+r"(a1) : "r"(a6) : "d0", "d1", "cc", "memory");
}
static void unlock_layer(struct Library *base, struct Layer *l)
{
    register struct Layer *a0 __asm("a0") = l;
    register struct Library *a6 __asm("a6") = base;
    __asm volatile ("jsr a6@(-102:W)" : "+r"(a0) : "r"(a6) : "d0", "d1", "a1", "cc", "memory");
}

struct AWClip {
    struct AWClip *Next, *prev;
    struct Layer *obscured;
    struct BitMap *BitMap;
    struct Rectangle bounds;
};

static ULONG bpp_of(ULONG fmt)
{
    if (fmt >= 1 && fmt <= 8) return 2;
    if (fmt == 9 || fmt == 10) return 3;
    if (fmt >= 11 && fmt <= 13) return 4;
    return 0;
}

static void msg_put(AARMessage *m, ULONG tag, ULONG a, ULONG b)
{
    memset(m, 0, sizeof(*m));
    CopyMem(&tag, m->bytes, 4);          /* the 68k is big-endian already */
    CopyMem(&a, m->bytes + 4, 4);
    CopyMem(&b, m->bytes + 8, 4);
}
static ULONG msg_word(const AARMessage *m, int i)
{
    ULONG v;
    CopyMem((APTR)(m->bytes + i * 4), &v, 4);
    return v;
}

/* takes the next message from the app; FALSE when none is waiting.
   Requests it should never make get an empty answer. */
static BOOL take_msg(struct ARMGfx *g, AARMessage *m)
{
    AARServiceReq r;
    r.size = sizeof(r);
    while (AARServiceNext(g->h, &r) == AAR_OK) {
        r.result = AAR_E_NOSYS;
        AARServiceReply(g->h, &r);
    }
    return AARGetMessage(g->h, m) == AAR_OK;
}

/* waits for the app's HELO and maps the block it names; NULL if there is none */
static APTR map_block(struct ARMGfx *g, struct AARSharedMap *map)
{
    AARMessage m;
    int t;
    for (t = 0; t < 250; t++) {
        if (take_msg(g, &m) && msg_word(&m, 0) == AWA_HELO) break;
        Delay(1);
    }
    if (t >= 250 || !msg_word(&m, 2)) return NULL;
    map->size = sizeof(*map);
    if (AARSharedMap(g->h, msg_word(&m, 1), msg_word(&m, 2), 0, map) != AAR_OK) return NULL;
    return (APTR)map->base;
}

/* a window that needs more pixels than there are: the app makes more */
static BOOL grow_pixels(struct ARMGfx *g, ULONG bytes)
{
    AARMessage m;
    if (bytes > (AWA_MAX_MIB << 20)) return FALSE;
    if (g->pix) AARSharedUnmap(g->h, &g->pixmap);
    g->pix = NULL;
    msg_put(&m, AWA_SIZE, bytes, 0);
    if (AARSendMessage(g->h, &m) == AAR_OK) g->pix = (const UBYTE *)map_block(g, &g->pixmap);
    return g->pix != NULL;
}

void armgfx_close(struct ARMGfx *g)
{
    if (!g) return;
    if (g->h) {
        AARMessage m;
        msg_put(&m, AWA_QUIT, 0, 0);
        AARSendMessage(g->h, &m);
        Delay(5);
        if (g->pix) AARSharedUnmap(g->h, &g->pixmap);
        if (g->blk) AARSharedUnmap(g->h, &g->map);
        AARStop(g->h);
        AARClose(g->h);
    }
    if (g->layers) CloseLibrary(g->layers);
    if (g->p96) CloseLibrary(g->p96);
    FreeVec(g);
    if (AARBase) { CloseLibrary(AARBase); AARBase = NULL; }
}

struct ARMGfx *armgfx_open(char *err, int errsize) { return armgfx_open_app("PROGDIR:AmiWave.arm", err, errsize); }

struct ARMGfx *armgfx_open_app(const char *file, char *err, int errsize)
{
    struct ARMGfx *g;
    ULONG reason = 0;
    LONG r;

    const char *name = (const char *)FilePart((STRPTR)file);
    BPTR l = Lock((STRPTR)file, ACCESS_READ);
    if (!l) { aw_strlcpy(err, name, errsize); strncat(err, " is missing", errsize - strlen(err) - 1); return NULL; }
    UnLock(l);
    AARBase = OpenLibrary((STRPTR)AAR_LIB_NAME, AAR_LIB_VERSION);
    if (!AARBase) { aw_strlcpy(err, "No aar.library (ZZ9000 drivers)", errsize); return NULL; }
    g = AllocVec(sizeof(*g), MEMF_PUBLIC | MEMF_CLEAR);
    if (!g) { CloseLibrary(AARBase); AARBase = NULL; aw_strlcpy(err, "Out of memory", errsize); return NULL; }
    g->p96 = OpenLibrary((STRPTR)"Picasso96API.library", 2);
    g->layers = OpenLibrary((STRPTR)"layers.library", 39);
    g->ext = (aar_client_ext_zz9000 *)AARExt(AAR_PLATFORM_ZZ9000, AAR_EXT_ZZ9000_CLIENT);
    if (!g->p96 || !g->layers || !CyberGfxBase || !AAR_CLIENT_EXT_ZZ9000_COVERS(g->ext, surface_copy) ||
        !g->ext->surface_can_copy || !g->ext->surface_copy) {
        aw_strlcpy(err, "The card can't copy to the screen (old drivers?)", errsize);
        goto fail;
    }
    r = AAROpen(&g->h, NULL, &reason);
    if (r != AAR_OK) { g->h = NULL; aw_strlcpy(err, "The ZZ9000 has no room for an app", errsize); goto fail; }
    AARSetTags(g->h, AAR_TAG_SHARED_MIB, AWA_MAX_MIB + 1, TAG_DONE);
    if (AARLoadFile(g->h, file) != AAR_OK || AARStart(g->h, NULL, 0) != AAR_OK) {
        aw_strlcpy(err, name, errsize);
        strncat(err, " didn't start", errsize - strlen(err) - 1);
        goto fail;
    }
    /* the app answers with the block for the state */
    g->blk = (volatile UBYTE *)map_block(g, &g->map);
    if (!g->blk) { aw_strlcpy(err, name, errsize); strncat(err, " doesn't answer", errsize - strlen(err) - 1); goto fail; }
    return g;
fail:
    armgfx_close(g);
    return NULL;
}

BOOL armgfx_screen_ok(struct ARMGfx *g, struct Window *win)
{
    struct BitMap *bm = win->RPort->BitMap;
    ULONG fmt = cgx_attr(bm, CYBRMATTR_PIXFMT), board;
    g->copy_ok = FALSE;
    g->fmt = fmt;
    g->bpp = bpp_of(fmt);
    if (!g->bpp || g->bpp != cgx_attr(bm, CYBRMATTR_BPPIX)) return FALSE;
    board = p96_attr(g->p96, bm, P96BMA_BOARDMEMBASE);
    if (!board) return FALSE;
    g->copy_ok = g->ext->surface_can_copy((const void *)g->blk, (const void *)board) == AAR_OK;
    return g->copy_ok;
}

BOOL armgfx_busy(struct ARMGfx *g) { return g && g->pending; }

static BOOL send_draw(struct ARMGfx *g);

BOOL armgfx_start(struct ARMGfx *g, const struct HQState *st)
{
    volatile ULONG *hd;
    ULONG has = 0, need = (ULONG)st->w * st->h * g->bpp;
    if (!g->copy_ok) return FALSE;
    if ((!g->pix || need > g->pixmap.bytes) && !grow_pixels(g, need)) return FALSE;
    hd = (volatile ULONG *)(g->blk + AWA_STATE_OFF);

    hd[AWA_H_W] = st->w; hd[AWA_H_H] = st->h;
    hd[AWA_H_PIXFMT] = g->fmt; hd[AWA_H_BPP] = g->bpp;
    hd[AWA_H_HQ_SIZE] = sizeof(struct HQState);
    hd[AWA_H_HQ_NRECTS] = offsetof(struct HQState, nrects);
    hd[AWA_H_HQ_TITLE] = offsetof(struct HQState, title);
    hd[AWA_H_VIZ_SIZE] = sizeof(struct Viz);
    hd[AWA_H_VIZ_HIST] = offsetof(struct Viz, hist);
    hd[AWA_H_VIZ_BANDS] = VIZ_BANDS;
    CopyMem((APTR)st, (APTR)(g->blk + AWA_HQ_OFF), sizeof(*st));
    if (st->lit) { CopyMem((APTR)st->lit, (APTR)(g->blk + AWA_ARR_OFF), 64 * 4); has |= 1; }
    if (st->peakrow) { CopyMem((APTR)st->peakrow, (APTR)(g->blk + AWA_ARR_OFF + 256), 64 * 4); has |= 2; }
    if (st->scope) { CopyMem((APTR)st->scope, (APTR)(g->blk + AWA_ARR_OFF + 512), 512); has |= 4; }
    if (st->viz) { CopyMem((APTR)st->viz, (APTR)(g->blk + AWA_VIZ_OFF), sizeof(struct Viz)); has |= 8; }
    if (st->title) { aw_strlcpy((char *)(g->blk + AWA_TXT_OFF), st->title, 256); has |= 16; }
    if (st->artist) { aw_strlcpy((char *)(g->blk + AWA_TXT_OFF + 256), st->artist, 256); has |= 32; }
    if (st->status) { aw_strlcpy((char *)(g->blk + AWA_TXT_OFF + 512), st->status, 256); has |= 64; }
    if (st->perf) { aw_strlcpy((char *)(g->blk + AWA_TXT_OFF + 768), st->perf, 256); has |= 128; }
    CopyMem((APTR)st->grad, (APTR)(g->blk + AWA_COL_OFF), 15);
    CopyMem((APTR)st->peak, (APTR)(g->blk + AWA_COL_OFF + 15), 3);
    CopyMem((APTR)st->bg, (APTR)(g->blk + AWA_COL_OFF + 18), 9);
    hd[AWA_H_HAS] = has;
    return send_draw(g);
}

/* the same for an app with a state of its own */
BOOL armgfx_start_data(struct ARMGfx *g, const void *data, ULONG bytes, ULONG w, ULONG h)
{
    volatile ULONG *hd = (volatile ULONG *)(g->blk + AWA_STATE_OFF);
    ULONG need = w * h * g->bpp;
    if (!g->copy_ok || bytes > AWA_STATE_BYTES - AWA_HQ_OFF) return FALSE;
    if ((!g->pix || need > g->pixmap.bytes) && !grow_pixels(g, need)) return FALSE;
    hd[AWA_H_W] = w; hd[AWA_H_H] = h;
    hd[AWA_H_PIXFMT] = g->fmt; hd[AWA_H_BPP] = g->bpp;
    CopyMem((APTR)data, (APTR)(g->blk + AWA_HQ_OFF), bytes);
    return send_draw(g);
}

static BOOL send_draw(struct ARMGfx *g)
{
    AARMessage m;
    ((volatile ULONG *)(g->blk + AWA_STATE_OFF))[AWA_H_SEQ] = ++g->seq;
    AARSharedPublish(g->h, &g->map, 0, AWA_STATE_BYTES);
    msg_put(&m, AWA_DRAW, g->seq, 0);
    if (AARSendMessage(g->h, &m) != AAR_OK) return FALSE;
    g->pending = g->seq;
    return TRUE;
}

/* where a frame's pixels go: the box they fill, on the screen */
struct Target {
    const UBYTE *src;
    UBYTE *base;
    ULONG pitch, bpr, bpp;
    LONG x, y;
};

/* the 68k copies one changed rectangle over the bus, around other windows */
static void copy_rect(const struct Target *t, const struct Layer *L, LONG ax, LONG ay, LONG bx, LONG by)
{
    const struct AWClip *cr;
    for (cr = (const struct AWClip *)L->ClipRect; cr; cr = cr->Next) {
        LONG x0 = ax, y0 = ay, x1 = bx, y1 = by;
        if (cr->obscured) continue;
        if (x0 < cr->bounds.MinX) x0 = cr->bounds.MinX;
        if (y0 < cr->bounds.MinY) y0 = cr->bounds.MinY;
        if (x1 > cr->bounds.MaxX) x1 = cr->bounds.MaxX;
        if (y1 > cr->bounds.MaxY) y1 = cr->bounds.MaxY;
        if (x1 < x0) continue;
        for (; y0 <= y1; y0++)
            CopyMem((APTR)(t->src + (y0 - t->y) * t->pitch + (x0 - t->x) * t->bpp),
                    t->base + y0 * t->bpr + x0 * t->bpp, (x1 - x0 + 1) * t->bpp);
    }
}

/* The card copies the whole box at once if nothing covers it. It only takes
   the start of a block as the source, so not the parts beside other windows. */
static BOOL card_copy(struct ARMGfx *g, const struct Target *t, const struct Layer *L, LONG bx, LONG by)
{
    const struct AWClip *cr;
    for (cr = (const struct AWClip *)L->ClipRect; cr; cr = cr->Next)
        if (!cr->obscured && t->x >= cr->bounds.MinX && t->y >= cr->bounds.MinY &&
            bx <= cr->bounds.MaxX && by <= cr->bounds.MaxY)
            return g->ext->surface_copy(t->src, t->pitch, t->base + t->y * t->bpr + t->x * t->bpp, t->bpr,
                                        (bx - t->x + 1) * t->bpp, by - t->y + 1) == AAR_OK;
    return FALSE;
}

static void show_frame(struct ARMGfx *g, struct Window *win, int cx0, int cy0, UBYTE *base, ULONG bpr)
{
    volatile ULONG *hd = (volatile ULONG *)(g->blk + AWA_STATE_OFF);
    const struct Layer *L = win->RPort->Layer;          /* (the inner one, with GimmeZeroZero) */
    int gzz = (win->Flags & WFLG_GIMMEZEROZERO) != 0;
    LONG ox = L->bounds.MinX + cx0, oy = L->bounds.MinY + cy0;      /* the picture on the screen */
    LONG mx = L->bounds.MaxX - (gzz ? 0 : win->BorderRight), my = L->bounds.MaxY - (gzz ? 0 : win->BorderBottom), bx, by;
    ULONG k, n = hd[AWA_H_NRECTS], a = hd[AWA_H_BOX], b = hd[AWA_H_BOX2];
    struct Target t;

    if (!n) return;
    if (n > AWA_MAX_RECTS) n = AWA_MAX_RECTS;
    t.src = g->pix; t.base = base;
    t.pitch = hd[AWA_H_PITCH]; t.bpr = bpr; t.bpp = g->bpp;
    t.x = ox + (a >> 16); t.y = oy + (a & 0xffff);
    bx = t.x + (b >> 16) - 1; by = t.y + (b & 0xffff) - 1;
    if (bx > mx) bx = mx;           /* the window may have shrunk since */
    if (by > my) by = my;
    if (bx < t.x || by < t.y || card_copy(g, &t, L, bx, by)) return;

    AARSharedAcquire(g->h, &g->pixmap, 0, g->pixmap.bytes);
    for (k = 0; k < n; k++) {
        LONG x, y;
        a = hd[AWA_H_RECTS + k * 2]; b = hd[AWA_H_RECTS + k * 2 + 1];
        x = ox + (a >> 16); y = oy + (a & 0xffff);
        bx = x + (b >> 16) - 1; by = y + (b & 0xffff) - 1;
        copy_rect(&t, L, x, y, bx > mx ? mx : bx, by > my ? my : by);
    }
}

BOOL armgfx_finish(struct ARMGfx *g, struct Window *win, int cx0, int cy0)
{
    volatile ULONG *hd = (volatile ULONG *)(g->blk + AWA_STATE_OFF);
    AARMessage m;
    ULONG base = 0, bpr = 0;
    struct TagItem tags[3];
    APTR lk;
    int t;

    if (!g->pending) return TRUE;
    for (t = 0; t < 100; t++) {             /* up to 2 seconds */
        if (take_msg(g, &m) && msg_word(&m, 0) == AWA_DONE && msg_word(&m, 1) == g->pending) break;
        Delay(1);
    }
    g->pending = 0;
    if (t >= 100) return FALSE;
    AARSharedAcquire(g->h, &g->map, 0, AWA_STATE_BYTES);
    if (hd[AWA_H_STATUS] != 0) return FALSE;

    tags[0].ti_Tag = LBMI_BYTESPERROW; tags[0].ti_Data = (ULONG)&bpr;
    tags[1].ti_Tag = LBMI_BASEADDRESS; tags[1].ti_Data = (ULONG)&base;
    tags[2].ti_Tag = TAG_DONE;
    lock_layer(g->layers, win->RPort->Layer);
    lk = cgx_lock(win->RPort->BitMap, tags);
    if (lk && base) show_frame(g, win, cx0, cy0, (UBYTE *)base, bpr);
    if (lk) cgx_unlock(lk);
    unlock_layer(g->layers, win->RPort->Layer);
    return lk != NULL;
}

#else   /* other systems: no ZZ9000 */

struct ARMGfx *armgfx_open(char *err, int errsize)
{
    extern void aw_strlcpy(char *, const char *, LONG);
    aw_strlcpy(err, "ARM drawing needs the ZZ9000 (68k builds)", errsize);
    return NULL;
}
void armgfx_close(struct ARMGfx *g) { (void)g; }
BOOL armgfx_screen_ok(struct ARMGfx *g, struct Window *w) { (void)g; (void)w; return FALSE; }
BOOL armgfx_start(struct ARMGfx *g, const struct HQState *st) { (void)g; (void)st; return FALSE; }
BOOL armgfx_busy(struct ARMGfx *g) { (void)g; return FALSE; }
BOOL armgfx_finish(struct ARMGfx *g, struct Window *w, int x, int y) { (void)g; (void)w; (void)x; (void)y; return FALSE; }

#endif
