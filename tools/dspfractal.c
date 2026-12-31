/*
 * DSP Fractal - Julia sets worked out by the AA3000+'s DSP3210, in a window on
 * Workbench, moving to the beat of what AmiWave plays.
 *
 * The DSP (PROGDIR:DSPFractal.dsp, made by tools/gendspjulia.py) works out the
 * points and nothing else; the 68k turns them into pixels (fractal.h). The
 * beat comes from AmiWave through its public semaphore (src/meter.h). While
 * this runs, AmiWave's visualiser leaves the DSP to it; when AmiWave wants to
 * decode with the DSP, this lets go of it, and the last picture dances on.
 *
 * Start from Workbench or a Shell; close the window to quit.
 */
#include <exec/types.h>
#include "awversion.h"
#include <exec/memory.h>
#include <exec/io.h>
#include <exec/execbase.h>
#include <dos/dos.h>
#include <dos/var.h>
#include <devices/timer.h>
#include <libraries/gadtools.h>
#include <intuition/intuition.h>
#include <intuition/screens.h>
#include <graphics/gfxbase.h>
#include <proto/exec.h>
#include <proto/dos.h>
#include <proto/intuition.h>
#include <proto/graphics.h>
#include <proto/gadtools.h>
#include <proto/timer.h>
#include <clib/alib_protos.h>
#include <string.h>
#include <stdlib.h>
#include <stdio.h>
#include "meter.h"
#include "fractal.h"

#define TITLE   "DSP Fractal"           /* (AmiWave's Snapshot window looks for it) */
#define SNAPVAR "AmiWave/DSPFractal.win"
#define COLVAR  "AmiWave/DSPFractal"
#define MODULE  "PROGDIR:DSPFractal.dsp"

static const char version[] __attribute__((used)) = AW_VERSTAG("DSPFractal") " part of AmiWave";

/* ---- the clock ---- */

__typeof__(TimerBase) TimerBase;
static struct timerequest treq;
static ULONG clock_hz;

static ULONG now(void)
{
    struct EClockVal v;
    clock_hz = ReadEClock(&v);
    return v.ev_lo;
}

/* 1/10 ms since t0 (good for some minutes) */
static ULONG since(ULONG t0)
{
    ULONG d = now() - t0;
    return d / (clock_hz / 10000);
}

/* ---- the DSP: Thomas Winischhofer's dsp3210.device and .library ---- */

#define DSP_INIT          (CMD_NONSTD)
#define DSP_HALT          (CMD_NONSTD + 1)
#define DSP_START         (CMD_NONSTD + 2)
#define DSP_TRIGGERINT1   (CMD_NONSTD + 15)
#define DSP_SETSTARTADDR  (CMD_NONSTD + 26)
#define DSPF_EXCLUSIVE    1
#define DSP3210_GSYMTABLEID 0x00fc2011

#define ST_BOOTED 1
#define ST_DONE   3
#define ST_DEAD   0x80000000UL

struct GlobSymHeader {
    ULONG  d32_GSID;
    APTR   d32_UserSymbols;
    struct MinList d32_Symbols;
};
struct FOut { ULONG status, seq; };

static struct MsgPort *port;
static struct IOStdReq *req;
static BOOL dev_open, running, started;
static struct Library *DSP3210Base;
static APTR module;
static struct GlobSymHeader symtab;
static volatile struct FJob *fin;
static volatile struct FOut *fout;

static APTR DSPLoadModChip(const char *name, struct GlobSymHeader *gs, APTR unit)
{
    register APTR d0 __asm("d0");
    register const char *a0 __asm("a0") = name;
    register struct GlobSymHeader *a1 __asm("a1") = gs;
    register APTR a2 __asm("a2") = unit;
    register struct Library *a6 __asm("a6") = DSP3210Base;
    __asm volatile ("jsr a6@(-78:W)" : "=r"(d0), "+r"(a0), "+r"(a1) : "r"(a2), "r"(a6) : "d1", "cc", "memory");
    return d0;
}

static void DSPUnloadMod(APTR mod, APTR unit)
{
    register APTR a0 __asm("a0") = mod;
    register APTR a1 __asm("a1") = unit;
    register struct Library *a6 __asm("a6") = DSP3210Base;
    __asm volatile ("jsr a6@(-54:W)" : "+r"(a0), "+r"(a1) : "r"(a6) : "d0", "d1", "cc", "memory");
}

static ULONG DSPFindSymbol(struct GlobSymHeader *gs, const char *name)
{
    register ULONG d0 __asm("d0");
    register struct GlobSymHeader *a0 __asm("a0") = gs;
    register const char *a1 __asm("a1") = name;
    register struct Library *a6 __asm("a6") = DSP3210Base;
    __asm volatile ("jsr a6@(-60:W)" : "=r"(d0), "+r"(a0), "+r"(a1) : "r"(a6) : "d1", "cc", "memory");
    return d0;
}

static void DSPFreeAllSymbolTables(struct GlobSymHeader *gs)
{
    register struct GlobSymHeader *a0 __asm("a0") = gs;
    register struct Library *a6 __asm("a6") = DSP3210Base;
    __asm volatile ("jsr a6@(-90:W)" : "+r"(a0) : "r"(a6) : "d0", "d1", "a1", "cc", "memory");
}

static BYTE dev_cmd(UWORD cmd, APTR data)
{
    req->io_Command = cmd;
    req->io_Flags = IOF_QUICK;
    req->io_Data = data;
    req->io_Offset = 0;
    req->io_Length = 0;
    DoIO((struct IORequest *)req);
    return req->io_Error;
}

static ULONG dsp_status(void)
{
    CacheClearE((APTR)fout, sizeof(struct FOut), CACRF_ClearD);
    return fout->status;
}

static void dsp_close(void)
{
    if (dev_open) {
        if (started) dev_cmd(DSP_HALT, NULL);
        if (module && DSP3210Base) DSPUnloadMod(module, req->io_Unit);
    }
    if (DSP3210Base) {
        DSPFreeAllSymbolTables(&symtab);
        CloseLibrary(DSP3210Base);
    }
    if (dev_open) CloseDevice((struct IORequest *)req);
    if (req) DeleteIORequest((struct IORequest *)req);
    if (port) DeleteMsgPort(port);
    port = NULL;
    req = NULL;
    dev_open = running = started = FALSE;
    DSP3210Base = NULL;
    module = NULL;
    fin = NULL;
    fout = NULL;
}

/* NULL: the DSP is running our program; else why not. *busy: worth trying again */
static const char *dsp_open(int *busy)
{
    const char *why = NULL;
    ULONG entry, in, out;
    BPTR l;
    int i;

    *busy = 0;
    port = CreateMsgPort();
    if (port) req = (struct IOStdReq *)CreateIORequest(port, sizeof(struct IOStdReq));
    if (!req) { dsp_close(); return "out of memory"; }
    if (OpenDevice((STRPTR)"dsp3210.device", 0xffff, (struct IORequest *)req, DSPF_EXCLUSIVE) != 0) {
        struct Device *d;
        dsp_close();
        Forbid();
        d = (struct Device *)FindName(&SysBase->DeviceList, (STRPTR)"dsp3210.device");
        if (d && d->dd_Library.lib_OpenCnt) *busy = 1;
        Permit();
        if (*busy) return "the DSP is busy";
        l = Lock((STRPTR)"DEVS:dsp3210.device", ACCESS_READ);
        if (l) UnLock(l);
        return l ? "no DSP3210 found" : "needs dsp3210.device";
    }
    dev_open = TRUE;
    memset(&symtab, 0, sizeof(symtab));
    symtab.d32_GSID = DSP3210_GSYMTABLEID;
    NewList((struct List *)&symtab.d32_Symbols);
    DSP3210Base = OpenLibrary((STRPTR)"dsp3210.library", 7);
    if (!DSP3210Base) why = "needs dsp3210.library 7";
    else if (dev_cmd(DSP_INIT, NULL) != 0) why = "the DSP can't be set up";
    else {
        module = DSPLoadModChip(MODULE, &symtab, req->io_Unit);
        if ((ULONG)module & 1) { module = NULL; why = "can't load DSPFractal.dsp"; }
    }
    if (why || !module) { dsp_close(); return why ? why : "can't load DSPFractal.dsp"; }
    entry = DSPFindSymbol(&symtab, "juliamain");
    in = DSPFindSymbol(&symtab, "data_input");
    out = DSPFindSymbol(&symtab, "data_output");
    if (!entry || !in || !out) { dsp_close(); return "DSPFractal.dsp is damaged"; }
    fin = (struct FJob *)in;
    fout = (struct FOut *)out;
    fout->status = 0;
    fout->seq = 0;
    CacheClearE((APTR)fout, sizeof(struct FOut), CACRF_ClearD);
    started = TRUE;
    if (dev_cmd(DSP_SETSTARTADDR, (APTR)entry) != 0 || dev_cmd(DSP_START, NULL) != 0) {
        dsp_close();
        return "the DSP did not start";
    }
    for (i = 0; i < 50 && dsp_status() != ST_BOOTED; i++) Delay(1);
    if (fout->status != ST_BOOTED) { dsp_close(); *busy = 1; return "the DSP did not answer"; }
    running = TRUE;
    return NULL;
}

/* ---- AmiWave ---- */

static struct AWMeter *meter(void)      /* in Forbid() */
{
    struct AWMeter *m = (struct AWMeter *)FindSemaphore((STRPTR)AW_METER_NAME);
    return m && m->version >= 4 ? m : NULL;
}

static int aw_here, aw_playing, aw_wants;
static ULONG bass_seen;

/* say we are here, and hear what is new: the bass levels since the last time */
static int ask_amiwave(int have_dsp, UWORD *bass)
{
    static ULONG count;
    struct AWMeter *m;
    int n = 0;
    if (!++count) count = 1;
    Forbid();
    m = meter();
    if (m) {
        m->guest_beat = count;
        m->guest_dsp = have_dsp;
        aw_playing = m->playing != 0;
        aw_wants = m->dsp_wanted != 0;
        if (!aw_here || m->bass_seq - bass_seen > 8) bass_seen = m->bass_seq;
        while (bass_seen != m->bass_seq) { bass_seen++; bass[n++] = m->bass[bass_seen & 7]; }
        aw_here = 1;
    } else
        aw_here = aw_playing = aw_wants = 0;
    Permit();
    return n;
}

static void leave_amiwave(void)
{
    struct AWMeter *m;
    Forbid();
    m = meter();
    if (m) { m->guest_dsp = 0; m->guest_beat = 0; }
    Permit();
}

/* ---- the screen: true colour with cybergraphics (RTG), else pens ---- */

static struct Library *CyberGfxBase;
static int rtg;
#define CYBRMATTR_DEPTH      0x80000003UL
#define CYBRMATTR_ISCYBERGFX 0x80000007UL
#define RECTFMT_ARGB         2

static ULONG cgx_attr(struct BitMap *bm, ULONG attr)
{
    register ULONG d0 __asm("d0") = attr;
    register struct BitMap *a0 __asm("a0") = bm;
    register struct Library *a6 __asm("a6") = CyberGfxBase;
    __asm volatile ("jsr a6@(-96:W)" : "+r"(d0), "+r"(a0) : "r"(a6) : "d1", "a1", "cc", "memory");
    return d0;
}

static void cgx_write(APTR src, UWORD mod, struct RastPort *rp, UWORD dx, UWORD dy, UWORD w, UWORD h)
{
    register ULONG d0 __asm("d0") = 0;
    register ULONG d1 __asm("d1") = 0;
    register ULONG d2 __asm("d2") = mod;
    register ULONG d3 __asm("d3") = dx;
    register ULONG d4 __asm("d4") = dy;
    register ULONG d5 __asm("d5") = w;
    register ULONG d6 __asm("d6") = h;
    register ULONG d7 __asm("d7") = RECTFMT_ARGB;
    register APTR a0 __asm("a0") = src;
    register struct RastPort *a1 __asm("a1") = rp;
    register struct Library *a6 __asm("a6") = CyberGfxBase;
    __asm volatile ("jsr a6@(-126:W)"
                    : "+r"(d0), "+r"(d1), "+r"(a0), "+r"(a1)
                    : "r"(d2), "r"(d3), "r"(d4), "r"(d5), "r"(d6), "r"(d7), "r"(a6)
                    : "cc", "memory");
}

static void check_rtg(struct Screen *scr)
{
    CyberGfxBase = OpenLibrary((STRPTR)"cybergraphics.library", 40);
    rtg = CyberGfxBase && cgx_attr(scr->RastPort.BitMap, CYBRMATTR_ISCYBERGFX) &&
          cgx_attr(scr->RastPort.BitMap, CYBRMATTR_DEPTH) >= 15;
}

/* 256 colours or fewer: pens for the theme, bright and dark */
#define NBRIGHT 24
#define NDARK   8
static struct ColorMap *cmap;
static LONG pens[NBRIGHT + NDARK + 1];
static int have_pens;

static LONG pen_for(ULONG c)
{
    return ObtainBestPen(cmap, (c >> 16 & 255) * 0x01010101UL, (c >> 8 & 255) * 0x01010101UL, (c & 255) * 0x01010101UL,
                         OBP_Precision, PRECISION_IMAGE, OBP_FailIfBad, FALSE, TAG_DONE);
}

static void drop_pens(void)
{
    int i;
    if (!have_pens) return;
    for (i = 0; i <= NBRIGHT + NDARK; i++) if (pens[i] >= 0) ReleasePen(cmap, pens[i]);
    have_pens = 0;
}

static void take_pens(int theme)
{
    int i;
    drop_pens();
    if (rtg) return;
    for (i = 0; i < NBRIGHT; i++) pens[i] = pen_for(theme_rgb(theme, i * 1024 / NBRIGHT, 256));
    for (i = 0; i < NDARK; i++) pens[NBRIGHT + i] = pen_for(theme_rgb(theme, i * 1024 / NDARK, 112));
    pens[NBRIGHT + NDARK] = pen_for(0);
    have_pens = 1;
}

/* ---- the picture ---- */

static UWORD grid[2][GW_MAX * GH_MAX];
static struct Frac frac;
static int have_picture;
static ULONG *dspbuf;           /* Chip RAM: where the DSP puts its lines, one half being read */
#define DSPBUF_LONGS (GW_MAX * 3 / 2 * (GH_MAX / 2))
static APTR pix;
static ULONG pix_size;
static int pw, ph;              /* the window's inside */
static int psize = 1;           /* pixels drawn psize x psize, when they'd take too long otherwise */

/* returns the time working out the pixels took (1/10 ms), -1: no memory */
static LONG draw(struct Window *w, int t, LONG zoom, int theme, int shift, int pulse)
{
    static ULONG lut4[NLUT];
    static UBYTE lut1[NLUT];
    int i, k, b, mod = rtg ? pw : (pw + 15) & ~15;
    ULONG need = (ULONG)mod * ph * (rtg ? 4 : 1);
    ULONG t0;
    LONG took;
    if (pw < 8 || ph < 8) return 0;
    if (need > pix_size) {
        if (pix) FreeVec(pix);
        pix = AllocVec(need, MEMF_ANY);
        pix_size = pix ? need : 0;
        if (!pix) return -1;
    }
    t0 = now();
    for (i = 0; i < NLUT; i++) {
        shade(i, shift, pulse, &k, &b);
        if (rtg) lut4[i] = theme_rgb(theme, k, b);
        else {
            LONG p = pens[b < 48 ? NBRIGHT + NDARK : b < 150 ? NBRIGHT + k * NDARK / 1024 : k * NBRIGHT / 1024];
            lut1[i] = p < 0 ? 0 : (UBYTE)p;
        }
    }
    if (rtg) {
        draw_pixels(&frac, t, zoom, pw, ph, psize, lut4, pix, NULL, NULL, mod);
        took = since(t0);
        cgx_write(pix, mod * 4, w->RPort, 0, 0, pw, ph);
    } else {
        draw_pixels(&frac, t, zoom, pw, ph, psize, NULL, NULL, lut1, pix, mod);
        took = since(t0);
        WriteChunkyPixels(w->RPort, 0, 0, pw - 1, ph - 1, pix, mod);
    }
    return took;
}

/* ---- the DSP's work, grid by grid ---- */

static struct FJob job;
static ULONG seq, t_job, t_new, step = 1000;    /* when the DSP got its job, when the newest grid came, how long they take */
static int pending, half, newest, frames;
static int gw, gh;                      /* the job's grid */
static LONG points = 6000;              /* how many the DSP does in time */
static int asp_x = 1, asp_y = 1;        /* a pixel's width and height */

/* the grid's size: as many points as the DSP does in time, in the window's shape */
static void choose_grid(void)
{
    LONG wx = (LONG)pw * asp_x, hy = (LONG)ph * asp_y, x = GW_MAX, y;
    if (wx < 1) wx = 1;
    if (hy < 1) hy = 1;
    while (wx > 4000 || hy > 4000) { wx = (wx >> 1) + 1; hy = (hy >> 1) + 1; }
    while (x > GW_MIN && (x * (x * hy / wx) > points || x * hy / wx > GH_MAX)) x -= 2;
    y = (x * hy / wx) & ~1;
    if (y < 32) y = 32;
    if (y > GH_MAX) y = GH_MAX;
    /* a little more or less isn't worth the jump */
    if (gw && x <= gw + 8 && x >= gw - 8 && (LONG)gh * x <= y * gw + 2 * gw && (LONG)gh * x >= y * gw - 2 * gw) return;
    gw = x;
    gh = y;
}

static void start_job(ULONG th, LONG push, ULONG rot)
{
    const ULONG *s = (const ULONG *)&job;
    volatile ULONG *d = (volatile ULONG *)fin;
    int i;
    choose_grid();
    make_job(&job, gw, gh, th, push, rot);
    job.seq = ++seq;
    job.out = (ULONG)(dspbuf + half * DSPBUF_LONGS);
    for (i = 0; i < (int)(sizeof(job) / 4); i++) d[i] = s[i];
    CacheClearE((APTR)fin, sizeof(job), CACRF_ClearD);
    t_job = now();
    pending = dev_cmd(DSP_TRIGGERINT1, NULL) == 0;
}

/* the grid the DSP has finished: the 68k's part, while the DSP does the next */
static void take_job(int which, int w, int h)
{
    const ULONG *in = dspbuf + which * DSPBUF_LONGS;
    BOOL same = have_picture && frac.gw == w && frac.gh == h;
    ULONG t;
    CacheClearE((APTR)in, DSPBUF_LONGS * 4, CACRF_ClearD);
    take_grid(grid[newest ^ 1], in, w, h);
    newest ^= 1;
    frac.now = grid[newest];
    frac.was = same ? grid[newest ^ 1] : frac.now;
    frac.gw = w;
    frac.gh = h;
    t = since(t_new);
    t_new = now();
    if (t > 200 && t < 5000) step += ((LONG)t - (LONG)step) / 4;
    have_picture = 1;
    frames++;
}

/* before the first picture: a line of text in the middle */
static void say(struct Window *w, UWORD *dpens, const char *s)
{
    struct RastPort *rp = w->RPort;
    int n = strlen(s);
    if (pw < 8 || ph < rp->TxHeight) return;
    SetAPen(rp, dpens[BACKGROUNDPEN]);
    RectFill(rp, 0, 0, pw - 1, ph - 1);
    while (n > 0 && TextLength(rp, (STRPTR)s, n) > pw) n--;
    SetAPen(rp, dpens[TEXTPEN]);
    SetDrMd(rp, JAM1);
    Move(rp, (pw - TextLength(rp, (STRPTR)s, n)) / 2, (ph - rp->TxHeight) / 2 + rp->TxBaseline);
    Text(rp, (STRPTR)s, n);
}

/* ---- the program ---- */

static struct NewMenu menus[] = {
    { NM_TITLE, (STRPTR)TITLE,             0, 0, 0, 0 },
    {  NM_ITEM, (STRPTR)"Snapshot window", (STRPTR)"S", 0, 0, (APTR)1 },
    {  NM_ITEM, NM_BARLABEL,               0, 0, 0, 0 },
    {  NM_ITEM, (STRPTR)"Quit",            (STRPTR)"Q", 0, 0, (APTR)2 },
    { NM_TITLE, (STRPTR)"Colours",         0, 0, 0, 0 },
    {  NM_ITEM, 0, (STRPTR)"1", CHECKIT, 0x3e, (APTR)10 },
    {  NM_ITEM, 0, (STRPTR)"2", CHECKIT, 0x3d, (APTR)11 },
    {  NM_ITEM, 0, (STRPTR)"3", CHECKIT, 0x3b, (APTR)12 },
    {  NM_ITEM, 0, (STRPTR)"4", CHECKIT, 0x37, (APTR)13 },
    {  NM_ITEM, 0, (STRPTR)"5", CHECKIT, 0x2f, (APTR)14 },
    {  NM_ITEM, 0, (STRPTR)"6", CHECKIT, 0x1f, (APTR)15 },
    {   NM_END, 0, 0, 0, 0, 0 }
};

static void save_var(const char *name, const char *v)
{
    SetVar((STRPTR)name, (STRPTR)v, strlen(v), GVF_GLOBAL_ONLY | GVF_SAVE_VAR);
}

static void snapshot(struct Window *w)
{
    char v[48];
    sprintf(v, "%ld %ld %ld %ld", (long)w->LeftEdge, (long)w->TopEdge, (long)w->Width, (long)w->Height);
    save_var(SNAPVAR, v);
}

int main(void)
{
    static char title[2][96];       /* the one showing and the next: Intuition keeps the pointer */
    int tsel = 0;
    struct Menu *strip = NULL;
    APTR vi = NULL;
    LONG sx = -1, sy = -1, sw = 0, sh = 0;
    struct Screen *scr = NULL;
    struct DrawInfo *dri = NULL;
    struct Window *w = NULL;
    BYTE old_pri = 0;
    const char *why = "Waiting for the DSP...", *said = NULL;
    int theme = 0, quit = 0, rc = 20, i, full = 1, busy = 1, retry = 0, retries = 0;
    /* the movement: a turn is 65536 * 256; the colours go round in 1024 * 256 */
    ULONG th = 0x230000, rot = 0, shift = 0, t_last, t_draw, t_fps, cost = 0;
    int slow = 0, quick = 0;
    LONG zoom = 0;                      /* the beat's push in, 0..256 << 8 */
    struct Beat beat;

    memset(&beat, 0, sizeof(beat));
    if (((struct Library *)GfxBase)->lib_Version < 40) return 20;      /* WriteChunkyPixels */
    if (OpenDevice((STRPTR)"timer.device", UNIT_ECLOCK, (struct IORequest *)&treq, 0) != 0) return 20;
    TimerBase = (void *)treq.tr_node.io_Device;
    make_tables();
    dspbuf = AllocMem(DSPBUF_LONGS * 4 * 2, MEMF_CHIP | MEMF_PUBLIC | MEMF_CLEAR);
    scr = LockPubScreen(NULL);
    if (!dspbuf || !scr) goto out;
    dri = GetScreenDrawInfo(scr);
    cmap = scr->ViewPort.ColorMap;
    check_rtg(scr);
    {
        char v[48];
        if (GetVar((STRPTR)COLVAR, (STRPTR)v, sizeof(v), GVF_GLOBAL_ONLY) > 0) {
            theme = atoi(v);
            if (theme < 0 || theme >= NTHEMES) theme = 0;
        }
        if (GetVar((STRPTR)SNAPVAR, (STRPTR)v, sizeof(v), GVF_GLOBAL_ONLY) > 0 &&
            sscanf(v, "%ld %ld %ld %ld", &sx, &sy, &sw, &sh) == 4 &&
            (sx < 0 || sy < 0 || sw < 80 || sh < 60 || sx + sw > scr->Width || sy + sh > scr->Height))
            sx = -1;
    }
    take_pens(theme);
    for (i = 0; i < NTHEMES; i++) {
        menus[5 + i].nm_Label = (STRPTR)theme_name[i];
        if (i == theme) menus[5 + i].nm_Flags |= CHECKED;
    }
    strcpy(title[0], TITLE);
    w = OpenWindowTags(NULL,
        WA_Title, (ULONG)title[0],
        WA_PubScreen, (ULONG)scr,
        sx >= 0 ? WA_Left : TAG_IGNORE, sx,
        sx >= 0 ? WA_Top : TAG_IGNORE, sy,
        sx >= 0 ? WA_Width : WA_InnerWidth, sx >= 0 ? sw : 256,
        sx >= 0 ? WA_Height : WA_InnerHeight, sx >= 0 ? sh : 176,
        WA_MinWidth, 100, WA_MinHeight, 70,
        WA_MaxWidth, -1, WA_MaxHeight, -1,
        WA_DragBar, TRUE, WA_DepthGadget, TRUE, WA_CloseGadget, TRUE,
        WA_SizeGadget, TRUE, WA_SizeBBottom, TRUE,
        WA_SimpleRefresh, TRUE,
        WA_GimmeZeroZero, TRUE,         /* what is drawn stays inside the borders, whatever the size */
        WA_IDCMP, IDCMP_CLOSEWINDOW | IDCMP_NEWSIZE | IDCMP_REFRESHWINDOW | IDCMP_MENUPICK,
        TAG_DONE);
    if (!w || !dri) goto out;
    if ((vi = GetVisualInfo(scr, TAG_DONE)) != NULL && (strip = CreateMenus(menus, TAG_DONE)) != NULL) {
        if (LayoutMenus(strip, vi, GTMN_NewLookMenus, TRUE, TAG_DONE)) SetMenuStrip(w, strip);
        else { FreeMenus(strip); strip = NULL; }
    }
    if (dri->dri_Resolution.X && dri->dri_Resolution.Y) { asp_x = dri->dri_Resolution.X; asp_y = dri->dri_Resolution.Y; }
    SetFont(w->RPort, dri->dri_Font);
    old_pri = SetTaskPri(FindTask(NULL), -1);       /* the music comes first */
    rc = 0;
    t_last = t_draw = t_fps = t_new = now();

    while (!quit) {
        struct IntuiMessage *im;
        UWORD bass[8];
        ULONG dt;
        int n;
        while ((im = (struct IntuiMessage *)GetMsg(w->UserPort)) != NULL) {
            if (im->Class == IDCMP_CLOSEWINDOW) quit = 1;
            if (im->Class == IDCMP_MENUPICK) {
                UWORD code = im->Code;
                while (code != MENUNULL) {
                    struct MenuItem *it = ItemAddress(strip, code);
                    int id;
                    if (!it) break;
                    id = (int)(ULONG)GTMENUITEM_USERDATA(it);
                    if (id == 1) snapshot(w);
                    if (id == 2) quit = 1;
                    if (id >= 10 && id < 10 + NTHEMES && id - 10 != theme) {
                        char v[16];
                        theme = id - 10;
                        take_pens(theme);
                        sprintf(v, "%d", theme);
                        save_var(COLVAR, v);
                    }
                    code = it->NextSelect;
                }
            }
            if (im->Class == IDCMP_NEWSIZE) { full = 1; psize = 1; slow = quick = 0; }
            if (im->Class == IDCMP_REFRESHWINDOW) { BeginRefresh(w); EndRefresh(w, TRUE); full = 1; }
            ReplyMsg((struct Message *)im);
        }
        if (SetSignal(0, 0) & SIGBREAKF_CTRL_C) quit = 1;
        if (quit) break;
        pw = w->GZZWidth;
        ph = w->GZZHeight;

        /* AmiWave: the music, and whether it wants the DSP */
        n = ask_amiwave(dev_open, bass);
        for (i = 0; i < n; i++) if (beat_feed(&beat, bass[i])) zoom = 256 << 8;
        dt = since(t_last);
        t_last = now();
        if (dt > 2000) dt = 2000;
        if (!aw_playing) {
            beat.level -= beat.level / 8;
            beat.pulse = beat.pulse * 7 / 8;
        }
        if (aw_wants) {
            if (dev_open) {
                dsp_close();
                ask_amiwave(0, bass);       /* at once: the player is waiting for it */
                pending = 0;
            }
            why = "AmiWave is using the DSP";
            retry = 25;
            retries = 0;
            busy = 1;
        } else if (!running && busy && --retry <= 0) {
            const char *e;
            ask_amiwave(1, bass);           /* first say so, then take it: so the player waits for us */
            if (!aw_wants) {
                e = dsp_open(&busy);
                if (e) { why = e; ask_amiwave(0, bass); }
                else { retries = 0; step = 1000; pending = 0; half = 0; }
                /* AmiWave's visualiser lets go of the DSP as soon as it hears of us */
                retry = ++retries < 20 ? 10 : 100;
            }
        }

        /* the movement: always slowly on, faster with the music */
        th += dt * (12 + beat.level / 8);
        rot += dt * 16;
        shift += dt * (1 + beat.level / 64 + beat.pulse / 24);
        zoom -= zoom / 64 * (LONG)(dt > 1500 ? 1500 : dt) / 32;
        if (zoom < 0) zoom = 0;

        /* the DSP: the next grid, then a look at the one it has done */
        if (running) {
            LONG push = 4096 + 140 + beat.level;
            if (!pending) start_job(th >> 8, push, rot >> 8);
            else {
                ULONG st = dsp_status();
                if (st == ST_DONE && fout->seq == seq) {
                    ULONG took = since(t_job);
                    int which = half, w0 = gw, h0 = gh;
                    LONG want;
                    if (took < 20) took = 20;
                    want = (LONG)gw * gh * 80 / (LONG)took * 10;    /* what it does in 80 ms */
                    points += (want - points) / 4;
                    if (points < 2000) points = 2000;
                    if (points > (LONG)GW_MAX * GH_MAX) points = (LONG)GW_MAX * GH_MAX;
                    half ^= 1;
                    start_job(th >> 8, push, rot >> 8);
                    take_job(which, w0, h0);
                } else if (st == ST_DEAD || since(t_job) > 30000) {     /* 3 seconds */
                    dsp_close();
                    pending = 0;
                    busy = 1;
                    retry = 50;
                    why = "the DSP stopped, trying again";
                }
            }
        }

        /* the picture: up to 25 a second, and never more than some 40 % of
           the 68k; where the pixels take too long, bigger ones */
        if (have_picture) {
            ULONG t_since = since(t_draw);
            if (t_since >= 390 && t_since >= cost * 5 / 2) {
                ULONG t = since(t_new) * 256 / step;
                LONG calc;
                t_draw = now();
                if (t >= 256) { t = 256; frac.was = frac.now; }
                calc = draw(w, (int)t, 4096 + zoom / 128, theme, (int)(shift >> 8), (int)beat.pulse);
                cost = (cost * 3 + since(t_draw)) / 4;
                if (calc < 0) { why = "out of memory"; break; }
                if (calc > 160 && psize < 4) { if (++slow >= 5) { psize++; slow = 0; } }
                else slow = 0;
                if (psize > 1 && calc * psize * psize / ((psize - 1) * (psize - 1)) < 110) {
                    if (++quick >= 50) { psize--; quick = 0; }
                } else quick = 0;
            }
        } else if (full || why != said) {
            say(w, dri->dri_Pens, why);
            said = why;
        }
        full = 0;

        if (since(t_fps) >= 10000) {            /* the title, once a second */
            char *s = title[tsel ^ 1];
            ULONG t = since(t_fps);
            t_fps = now();
            if (running) sprintf(s, TITLE ": %dx%d, %ld/s%s", gw, gh, (long)((frames * 10000L + t / 2) / t),
                                 aw_here ? "" : " (AmiWave isn't running)");
            else sprintf(s, TITLE ": %s", why);
            frames = 0;
            if (strcmp(s, title[tsel])) { tsel ^= 1; SetWindowTitles(w, (STRPTR)s, (STRPTR)-1); }
        }
        Delay(1);
    }
    SetTaskPri(FindTask(NULL), old_pri);

out:
    dsp_close();
    leave_amiwave();
    if (strip) { ClearMenuStrip(w); FreeMenus(strip); }
    if (vi) FreeVisualInfo(vi);
    if (w) CloseWindow(w);
    drop_pens();
    if (pix) FreeVec(pix);
    if (dspbuf) FreeMem(dspbuf, DSPBUF_LONGS * 4 * 2);      /* (after dsp_close: the DSP has stopped) */
    if (CyberGfxBase) CloseLibrary(CyberGfxBase);
    if (dri) FreeScreenDrawInfo(scr, dri);
    if (scr) UnlockPubScreen(NULL, scr);
    CloseDevice((struct IORequest *)&treq);
    (void)version;
    return rc;
}
