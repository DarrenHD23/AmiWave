/*
 * The Fractals, in a window on Workbench, moving to the beat of what AmiWave
 * plays. One program, four ways to work the points out:
 *
 *   -DFRACTAL_DSP  DSPFractal: the AA3000+'s DSP3210 (PROGDIR:DSPFractal.dsp,
 *                  made by tools/gendspjulia.py)
 *   -DFRACTAL_ARM  ARMFractal: the ZZ9000's ARM, which draws the whole picture
 *                  too (PROGDIR:ARMFractal.arm, from arm/awarm.c)
 *   -DFRACTAL_PPC  PPCFractal: the PowerPC, whole pictures too: on a classic
 *                  Amiga with WarpOS (PROGDIR:PPCFractal.ppc, from
 *                  ppc/fractal.c), on AmigaOS 4 and MorphOS by itself
 *   -DFRACTAL_68K  Fractal68k: the 68k itself, with its FPU if it has one
 *                  (fractalfpu.c), else with integers
 *
 * The types, the sums for the picture and the beat are in fractal.h. The beat
 * comes from AmiWave through its public semaphore (src/meter.h). While DSP
 * Fractal runs, AmiWave's visualiser leaves the DSP to it; when AmiWave wants
 * to decode with the DSP, it lets go, and the last picture dances on.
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
#include <devices/inputevent.h>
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
#ifdef FRACTAL_ARM
#define GW_MAX 640              /* (the grid is worked out and kept on the card) */
#define GH_MAX 480
#endif
#ifdef FRACTAL_PPC
#define GW_MAX 320              /* (as in ppc/fractal.c) */
#define GH_MAX 240
#endif
#if defined(FRACTAL_ARM) || defined(FRACTAL_PPC)
#define FRACTAL_WHOLE           /* a whole picture each time, for where the view is */
#endif
#if defined(FRACTAL_PPC) && !defined(__mc68000__)
#define NATIVE                  /* this is a PowerPC program */
#include <cybergraphx/cybergraphics.h>
#include <proto/cybergraphics.h>
#endif
#include "fractal.h"

/* (AmiWave's Snapshot window looks for the titles) */
#if defined(FRACTAL_ARM)
#define TITLE   "ARM Fractal"
#define VERNAME "ARMFractal"
#elif defined(FRACTAL_PPC)
#define TITLE   "PPC Fractal"
#define VERNAME "PPCFractal"
#elif defined(FRACTAL_68K)
#define TITLE   "68k Fractal"
#define VERNAME "Fractal68k"
#else
#define TITLE   "DSP Fractal"
#define VERNAME "DSPFractal"
#define MODULE  "PROGDIR:DSPFractal.dsp"
#endif
#define SNAPVAR "AmiWave/" VERNAME ".win"
#define SETVAR  "AmiWave/" VERNAME

static const char version[] __attribute__((used)) = AW_VERSTAG(VERNAME) " part of AmiWave";

/* ---- the clock ---- */

__typeof__(TimerBase) TimerBase;
#ifdef __amigaos4__
__typeof__(ITimer) ITimer;
#endif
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

#ifdef FRACTAL_DSP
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
#define DSPBUF_LONGS (GW_MAX * 3 / 2 * (GH_MAX / 2))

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
#endif

/* ---- AmiWave ---- */

static struct AWMeter *meter(void)      /* in Forbid() */
{
    struct AWMeter *m = (struct AWMeter *)FindSemaphore((STRPTR)AW_METER_NAME);
    return m && m->version >= 5 ? m : NULL;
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
#ifdef FRACTAL_DSP
        m->guest_beat = count;
        m->guest_dsp = have_dsp;
        aw_wants = m->dsp_wanted != 0;
#else
        m->listener_beat = count;
#endif
        aw_playing = m->playing != 0;
        if (!aw_here || m->bass_seq - bass_seen > 8) bass_seen = m->bass_seq;
        while (bass_seen != m->bass_seq) { bass_seen++; bass[n++] = m->bass[bass_seen & 7]; }
        aw_here = 1;
    } else
        aw_here = aw_playing = aw_wants = 0;
    Permit();
    (void)have_dsp;
    return n;
}

static void leave_amiwave(void)
{
#ifdef FRACTAL_DSP
    struct AWMeter *m;
    Forbid();
    m = meter();
    if (m) { m->guest_dsp = 0; m->guest_beat = 0; }
    Permit();
#endif
}

/* ---- the screen: true colour with cybergraphics (RTG), else pens ---- */

#ifdef FRACTAL_ARM
#include "awarm.h"
#include "armgfx.h"
struct Library *CyberGfxBase;          /* (armgfx.c uses it) */
#elif defined(NATIVE)
struct Library *CyberGfxBase;
#ifdef __amigaos4__
struct CyberGfxIFace *ICyberGfx;
#endif
#else
static struct Library *CyberGfxBase;
#endif
static int rtg;
#ifdef NATIVE
static ULONG cgx_attr(struct BitMap *bm, ULONG attr) { return GetCyberMapAttr(bm, attr); }
static void cgx_write(APTR src, UWORD mod, struct RastPort *rp, UWORD dx, UWORD dy, UWORD w, UWORD h)
{
    WritePixelArray(src, 0, 0, mod, rp, dx, dy, w, h, RECTFMT_ARGB);
}
#else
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

#ifndef FRACTAL_ARM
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

#endif
#endif

static void check_rtg(struct Screen *scr)
{
    CyberGfxBase = OpenLibrary((STRPTR)"cybergraphics.library", 40);
#ifdef __amigaos4__
    if (CyberGfxBase) ICyberGfx = (struct CyberGfxIFace *)GetInterface(CyberGfxBase, "main", 1, NULL);
    if (!ICyberGfx) return;
#endif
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

/* ---- the settings ---- */
static int set_random = 1, set_type, set_auto = 1, set_theme, set_mix = 1, set_beat = 1;
struct Window;
static void settle(struct Window *w, int keep);

/* ---- the grids ---- */
#include "fractalview.h"

/* after a job that took `took` (1/10 ms): how many points the next may have */
static void budget(ULONG took, ULONG aim, LONG least, LONG most)
{
    LONG want;
    if (took < 20) took = 20;
    want = (LONG)((unsigned long long)((ULONG)job_w.gw * job_w.gh) * aim / took);
    points += (want - points) / 4;
    if (points < least) points = least;
    if (points > most) points = most;
}

#ifndef FRACTAL_WHOLE
static UWORD grid[2][GW_MAX * GH_MAX];
static struct Frac frac;
static int newest;

/* an answer of a job taken in: the 68k's part */
static void take_work(const ULONG *in, const struct Work *w)
{
    BOOL same = have_picture && frac.gw == w->gw && frac.gh == w->gh && pic_w.t == w->t && pic_w.turns == w->turns;
    ULONG t;
    tables(w->t);
    take_grid(grid[newest ^ 1], in, w->gw, w->gh, w->turns, w->t->kernel, w->sym);
    /* blending needs both to show about the same place */
    if (same) {
        LONG dx = (w->v.x - pic_w.v.x) >> 4, dy = (w->v.y - pic_w.v.y) >> 4, dh = (w->v.h - pic_w.v.h) >> 2, u = w->v.h >> 10;
        if (dx > u || dx < -u || dy > u || dy < -u || dh > u * 6 || dh < -u * 6) same = FALSE;
    }
    newest ^= 1;
    frac.now = grid[newest];
    frac.was = same ? grid[newest ^ 1] : frac.now;
    frac.gw = w->gw;
    frac.gh = w->gh;
    pic_w = *w;
    t = since(t_new);
    t_new = now();
    if (t > 200 && t < 5000) step += ((LONG)t - (LONG)step) / 4;
    have_picture = 1;
    frames++;
}
#endif

#if defined(FRACTAL_DSP) || defined(FRACTAL_PPC)
/* for DSP Monitor and PPC Monitor: how busy we keep it, and with what */
static struct FractalMeter *fmeter;
static ULONG busy_since;

static BOOL meter_open(const char *name)
{
    fmeter = AllocVec(sizeof(*fmeter), MEMF_PUBLIC | MEMF_CLEAR);
    if (!fmeter) return FALSE;
    InitSemaphore(&fmeter->sem);
    fmeter->sem.ss_Link.ln_Name = (char *)name;
    fmeter->sem.ss_Link.ln_Pri = 0;
    fmeter->version = FRACTAL_METER_VERSION;
    fmeter->pct = -1;
    AddSemaphore(&fmeter->sem);
    return TRUE;
}

static void meter_close(void)
{
    if (!fmeter) return;
    Forbid();
    RemSemaphore(&fmeter->sem);
    Permit();
    ObtainSemaphore(&fmeter->sem);
    ReleaseSemaphore(&fmeter->sem);
    FreeVec(fmeter);
}

static void meter_say(LONG pct, const char *what)
{
    Forbid();
    fmeter->pct = pct > 100 ? 100 : pct;
    strncpy(fmeter->what, what, sizeof(fmeter->what) - 1);
    Permit();
}
#endif

#ifdef FRACTAL_DSP
static ULONG *dspbuf;           /* Chip RAM: where the DSP puts its lines, one half being read */
static int half;
static ULONG busy_t, part_t, part_lines;    /* for DSP Monitor: how long it really worked */

static BOOL eng_init(void)
{
    dspbuf = AllocMem(DSPBUF_LONGS * 4 * 2, MEMF_CHIP | MEMF_PUBLIC | MEMF_CLEAR);
    return dspbuf && meter_open(FRACTAL_METER_NAME);
}

static void eng_exit(void)
{
    dsp_close();
    meter_close();
    if (dspbuf) FreeMem(dspbuf, DSPBUF_LONGS * 4 * 2);      /* (the DSP has stopped) */
}

/* once a second */
static void eng_meter(const char *what)
{
    ULONG t = since(busy_since);
    meter_say(running && t ? (LONG)((unsigned long long)busy_t * 100 / t) : running ? 0 : -1, what);
    busy_t = 0;
    busy_since = now();
}

static void eng_start(void)
{
    const ULONG *s = (const ULONG *)&job;
    volatile ULONG *d = (volatile ULONG *)fin;
    int i;
    /* never more than the buffer holds: the DSP would write over whatever
       comes after it in Chip RAM */
    if ((job.points + 2) * 3 / 2 * (job.lines + 2) > DSPBUF_LONGS) return;
    job.seq = ++seq;
    job.out = (ULONG)(dspbuf + half * DSPBUF_LONGS);
    for (i = 0; i < FJOB_LONGS; i++) d[i] = s[i];
    CacheClearE((APTR)fin, sizeof(job), CACRF_ClearD);
    t_job = now();
    part_lines = 0;
    pending = dev_cmd(DSP_TRIGGERINT1, NULL) == 0;
}

/* 1: the answer is there; 0: not yet; -1: the DSP has stopped */
static int eng_poll(void)
{
    ULONG st = dsp_status(), took = since(t_job);
    if (st == ST_DONE && fout->seq == seq) {
        /* it was done some time since we last looked: how long it took, from
           how far it was then */
        ULONG all = job.lines + 2, est = part_lines ? (ULONG)((unsigned long long)part_t * all / part_lines) : took * 3 / 4;
        if (est < part_t) est = part_t;
        if (est > took) est = took;
        busy_t += est;
        budget(est, job_w.sym ? 800 : 1500, job_w.sym ? 3000 : 2800, (LONG)GW_MAX * GH_MAX);
        return 1;
    }
    if (st == ST_DEAD || took > 50000) return -1;
    CacheClearE((APTR)fin, sizeof(job), CACRF_ClearD);
    part_lines = (fin->out - job.out) / ((job_w.gw + job_w.gw / 2) * 4);
    if (part_lines > job.lines + 2) part_lines = 0;
    part_t = took;
    return 0;
}

static const ULONG *eng_answer(void)
{
    const ULONG *in = dspbuf + half * DSPBUF_LONGS;
    CacheClearE((APTR)in, DSPBUF_LONGS * 4, CACRF_ClearD);
    half ^= 1;
    return in;
}
#endif

#ifdef FRACTAL_68K
/* ---- the 68k: a few lines each time round ---- */
#define FC_NAME calc_int
#include "fractalcalc.h"
void calc_fpu(const struct FJob *j, int line, ULONG *out);

static ULONG answer[2][GW_MAX * 3 / 2 * GH_MAX];
static int half, line, running = 1, has_fpu;

static BOOL eng_init(void)
{
    has_fpu = (SysBase->AttnFlags & (AFF_68881 | AFF_68882 | AFF_FPU40)) != 0;
    points = 3000;
    return TRUE;
}
static void eng_exit(void) {}
static void eng_start(void) { line = 0; t_job = 0; pending = 1; }

static int eng_poll(void)
{
    ULONG t0 = now();
    ULONG *o = answer[half];
    int lines = (int)job.lines + 2, per = job_w.gw + job_w.gw / 2;
    while (line < lines) {
        if (has_fpu) calc_fpu(&job, line, o + line * per);
        else calc_int(&job, line, o + line * per);
        line++;
        if (since(t0) > 200) break;
    }
    t_job += since(t0);
    if (line < lines) return 0;
    budget(t_job, 800, job_w.sym ? 2400 : 2000, 12000);
    return 1;
}
static const ULONG *eng_answer(void) { const ULONG *a = answer[half]; half ^= 1; return a; }
#endif

#ifdef FRACTAL_ARM
/* ---- the ZZ9000's ARM (src/armgfx.c): a whole picture each time ---- */
static struct ARMGfx *arm;
#endif
#if defined(FRACTAL_ARM) || (defined(FRACTAL_PPC) && !defined(NATIVE))
void aw_strlcpy(char *dst, const char *src, LONG size)
{
    LONG i;
    if (size <= 0) return;
    for (i = 0; i < size - 1 && src[i]; i++) dst[i] = src[i];
    dst[i] = 0;
}
#endif

#ifdef FRACTAL_PPC
/* ---- the PowerPC: a whole picture each time, while the 68k copies the one
   before to the screen ---- */
#ifdef NATIVE
#define AW_FRACTAL_PICTURES
#endif
#include "fractalpic.h"

static int running, cur, psize = 1;
static struct Shot { APTR mem; ULONG size; int w, h, mod; } shot[2];
static ULONG *par;              /* what the picture needs (FP_ longs) */
static ULONG busy_sum;          /* since busy_since: how long it worked, in tb's (WarpOS: the PowerPC's clock) */
static ULONG took;              /* the last picture, 1/10 ms */

#ifdef NATIVE
static const char *ppc_open(void)
{
    static ULONG mem[FP_WORDS];
    par = mem;
    return NULL;
}
static void ppc_close(void)
{
    int i;
    for (i = 0; i < 2; i++) if (shot[i].mem) FreeVec(shot[i].mem);
}
static APTR shot_mem(ULONG size) { return AllocVec(size, MEMF_ANY); }
static void shot_free(APTR p) { FreeVec(p); }
static BOOL ppc_start(APTR out, ULONG size)
{
    (void)size;
    t_job = now();
    if (!fp_render(par, out)) return FALSE;
    took = since(t_job);
    busy_sum += took;
    return TRUE;
}
static BOOL ppc_wait(void) { return TRUE; }
static LONG ppc_load(void) { ULONG t = since(busy_since); return t ? (LONG)((unsigned long long)busy_sum * 100 / t) : 0; }
#else
#include "warpos.h"
#define PPC_STACK 32768
static struct Library *PowerPCBase;
static UBYTE *module, *ppc_stack;
static ULONG entry;
static struct AWPPCJob *pjob;
static struct AWPPCArgs pargs;  /* lives as long as a picture takes */
static ULONG tb_last, tb_per;   /* the PowerPC's clock: at the end of the last picture, ticks in 1/10 ms */
static ULONG tb_ref, t_ref, tb_then;

/* NULL: ready */
static const char *ppc_open(void)
{
    static char err[128];
    PowerPCBase = OpenLibrary((STRPTR)"powerpc.library", 14);
    if (!PowerPCBase) return "needs a PowerPC card and WarpOS (powerpc.library)";
    if (!load_module(PowerPCBase, "PPCFractal.ppc", &module, &entry, err)) return err;
    pjob = AllocVec32(PowerPCBase, sizeof(*pjob), MEMF_PUBLIC | MEMF_CLEAR);
    ppc_stack = AllocVec32(PowerPCBase, PPC_STACK, MEMF_PUBLIC);
    par = AllocVec32(PowerPCBase, FP_WORDS * 4, MEMF_PUBLIC | MEMF_CLEAR);
    if (!pjob || !ppc_stack || !par) return "out of memory";
    icache_invalidate(PowerPCBase);
    pjob->stack_top = (ULONG)ppc_stack + PPC_STACK - 64;
    pjob->cmd = AWPPC_CMD_LAYOUT;
    if (call_module(PowerPCBase, entry, pjob) != AWPPC_OK) return "the PowerPC did not start";
    if (pjob->pad[0] != FP_VERSION || pjob->pad[1] != FP_WORDS || pjob->pad[2] != (ULONG)NTYPES)
        return "PPCFractal.ppc is from another version";
    return NULL;
}

static APTR shot_mem(ULONG size) { return AllocVec32(PowerPCBase, size, MEMF_PUBLIC); }
static void shot_free(APTR p) { FreeVec32(PowerPCBase, p); }

static BOOL ppc_start(APTR out, ULONG size)
{
    pjob->cmd = AWPPC_CMD_FRACTAL;
    pjob->in = (ULONG)par;
    pjob->in_len = FP_WORDS * 4;
    pjob->out = (ULONG)out;
    pjob->out_max = size;
    pjob->status = AWPPC_ERR_CMD;
    memset(&pargs, 0, sizeof(pargs));
    pargs.PP_Code = (APTR)entry;
    pargs.PP_Regs[0] = (ULONG)pjob;
    pargs.PP_Flags = PPF_ASYNC;
    CacheClearU();                      /* push the 68k's writes first */
    t_job = now();
    return RunPPC(PowerPCBase, &pargs) == PPERR_SUCCESS;
}

static BOOL ppc_wait(void)
{
    ULONG ticks, t;
    WaitForPPC(PowerPCBase, &pargs);
    CacheClearU();                      /* drop what the 68k holds of the picture */
    if (pjob->status != AWPPC_OK) return FALSE;
    ticks = pjob->pad[5] - pjob->pad[4];
    tb_last = pjob->pad[5];
    busy_sum += ticks;
    /* its clock's rate, against ours, measured about once a second */
    t = since(t_ref);
    if (!t_ref || t > 30000) { t_ref = now(); tb_ref = tb_last; }
    else if (t > 10000) { tb_per = (tb_last - tb_ref) / t; t_ref = now(); tb_ref = tb_last; }
    took = tb_per ? ticks / tb_per : since(t_job);
    return TRUE;
}

static LONG ppc_load(void)
{
    ULONG all = tb_last - tb_then;
    tb_then = tb_last;
    return all >= 100 ? (LONG)(busy_sum / (all / 100)) : 0;
}

static void ppc_close(void)
{
    int i;
    if (!PowerPCBase) return;
    if (pending) WaitForPPC(PowerPCBase, &pargs);
    for (i = 0; i < 2; i++) if (shot[i].mem) FreeVec32(PowerPCBase, shot[i].mem);
    if (par) FreeVec32(PowerPCBase, par);
    if (ppc_stack) FreeVec32(PowerPCBase, ppc_stack);
    if (pjob) FreeVec32(PowerPCBase, pjob);
    if (module) FreeVec32(PowerPCBase, module);
    CloseLibrary(PowerPCBase);
}
#endif

static BOOL eng_init(void) { return meter_open(PPCFRACTAL_METER_NAME); }
static void eng_exit(void) { ppc_close(); meter_close(); }

/* once a second */
static void eng_meter(const char *what)
{
    meter_say(running ? ppc_load() : -1, what);
    busy_sum = 0;
    busy_since = now();
}
#endif

/* ---- drawing ---- */

/* the theme's colours for this moment: 0xRRGGBB, and the pens for them */
static void colours(const struct FType *t, int theme, int shift, int pulse, int fade, ULONG *lut4, UBYTE *lut1)
{
    int i, k, b;
    for (i = 0; i < NLUT; i++) {
        shade(i, t, shift, pulse, fade, &k, &b);
#ifndef FRACTAL_ARM
        if (!rtg) {
            LONG p = pens[b < 48 ? NBRIGHT + NDARK : b < 150 ? NBRIGHT + k * NDARK / 1024 : k * NBRIGHT / 1024];
            lut1[i] = p < 0 ? 0 : (UBYTE)p;
            continue;
        }
#endif
        lut4[i] = theme_rgb(theme, k, b);
    }
    (void)lut1;
}

#ifndef FRACTAL_WHOLE
static APTR pix;
static ULONG pix_size;
static int psize = 1;           /* pixels drawn psize x psize, when they'd take too long otherwise */

/* the newest grid, seen from v: the grid was made for where the view was going,
   so it is moved and zoomed to where it is. Returns the time working out the
   pixels took (1/10 ms), -1: no memory */
static LONG draw(struct Window *w, const struct FView *v, int t, LONG punch, int theme, int shift, int pulse, int fade)
{
    static ULONG lut4[NLUT];
    static UBYTE lut1[NLUT];
    int mod = rtg ? pw : (pw + 15) & ~15;
    ULONG need = (ULONG)mod * ph * (rtg ? 4 : 1), t0;
    LONG took, zoom, ox, oy, d = pic_w.v.h / pic_w.gh;
    if (pw < 8 || ph < 8) return 0;
    if (need > pix_size) {
        if (pix) FreeVec(pix);
        pix = AllocVec(need, MEMF_ANY);
        pix_size = pix ? need : 0;
        if (!pix) return -1;
    }
    t0 = now();
    zoom = (LONG)((unsigned long long)pic_w.v.h * punch / (ULONG)v->h);
    turned(v->x - pic_w.v.x, v->y - pic_w.v.y, 0 - pic_w.v.rot, &ox, &oy);
    if (d < 1) d = 1;
    ox = (LONG)(((long long)ox << 16) / d > 0x3fffffffLL ? 0x3fffffffL : ((long long)ox << 16) / d < -0x3fffffffLL ? -0x3fffffffL : ((long long)ox << 16) / d);
    oy = (LONG)(((long long)oy << 16) / d > 0x3fffffffLL ? 0x3fffffffL : ((long long)oy << 16) / d < -0x3fffffffLL ? -0x3fffffffL : ((long long)oy << 16) / d);
    colours(pic_w.t, theme, shift, pulse, fade, lut4, lut1);
    if (rtg) {
        draw_pixels(&frac, t, zoom, ox, oy, pw, ph, psize, lut4, pix, NULL, NULL, mod);
        took = since(t0);
        cgx_write(pix, mod * 4, w->RPort, 0, 0, pw, ph);
    } else {
        draw_pixels(&frac, t, zoom, ox, oy, pw, ph, psize, NULL, NULL, lut1, pix, mod);
        took = since(t0);
        WriteChunkyPixels(w->RPort, 0, 0, pw - 1, ph - 1, pix, mod);
    }
    return took;
}
#endif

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

/* ---- the settings and the menus ---- */

enum { ID_SNAP = 1, ID_QUIT, ID_RANDOM, ID_NEXT, ID_AUTO, ID_IN, ID_OUT, ID_RESET, ID_MIX, ID_MANUAL,
       ID_BEAT = 20, ID_THEME = 40, ID_TYPE = 100 };

static struct NewMenu menus[32 + NTYPES + NTHEMES];
static struct Menu *strip;

static struct NewMenu *add(struct NewMenu *m, int type, const char *label, const char *key, int id, int check)
{
    m->nm_Type = type;
    m->nm_Label = label ? (STRPTR)label : (STRPTR)NM_BARLABEL;
    m->nm_CommKey = (STRPTR)key;
    m->nm_Flags = check ? CHECKIT : 0;
    m->nm_MutualExclude = 0;
    m->nm_UserData = (APTR)(ULONG)id;
    return m + 1;
}

static void build_menus(void)
{
    static const char *const beat[3] = { "Gentle", "Normal", "Wild" };
    struct NewMenu *m = menus;
    int i;
    m = add(m, NM_TITLE, TITLE, NULL, 0, 0);
    m = add(m, NM_ITEM, "Snapshot window", "S", ID_SNAP, 0);
    m = add(m, NM_ITEM, NULL, NULL, 0, 0);
    m = add(m, NM_ITEM, "Quit", "Q", ID_QUIT, 0);
    m = add(m, NM_TITLE, "Fractal", NULL, 0, 0);
    m = add(m, NM_ITEM, "Random", "R", ID_RANDOM, 1);
    m = add(m, NM_ITEM, "Next", "N", ID_NEXT, 0);
    m = add(m, NM_ITEM, NULL, NULL, 0, 0);
    m = add(m, NM_ITEM, "Shapes", NULL, 0, 0);
    for (i = 0; i < NJULIAS; i++) m = add(m, NM_SUB, ftype[i].name, NULL, ID_TYPE + i, 1);
    m = add(m, NM_ITEM, "Sets to fly into", NULL, 0, 0);
    for (; i < NTYPES; i++) m = add(m, NM_SUB, ftype[i].name, NULL, ID_TYPE + i, 1);
    m = add(m, NM_TITLE, "View", NULL, 0, 0);
    m = add(m, NM_ITEM, "Automatic", "A", ID_AUTO, 1);
    m = add(m, NM_ITEM, "Manual (mouse)", "M", ID_MANUAL, 1);
    m = add(m, NM_ITEM, NULL, NULL, 0, 0);
    m = add(m, NM_ITEM, "Zoom in", "+", ID_IN, 0);
    m = add(m, NM_ITEM, "Zoom out", "-", ID_OUT, 0);
    m = add(m, NM_ITEM, "Whole picture", "0", ID_RESET, 0);
    m = add(m, NM_TITLE, "Colours", NULL, 0, 0);
    m = add(m, NM_ITEM, "Change with the fractal", "C", ID_MIX, 1);
    m = add(m, NM_ITEM, NULL, NULL, 0, 0);
    for (i = 0; i < NTHEMES; i++) m = add(m, NM_ITEM, theme_name[i], NULL, ID_THEME + i, 1);
    m = add(m, NM_TITLE, "Beat", NULL, 0, 0);
    for (i = 0; i < 3; i++) m = add(m, NM_ITEM, beat[i], NULL, ID_BEAT + i, 1);
    add(m, NM_END, NULL, NULL, 0, 0);
}

static void check(struct MenuItem *it)
{
    for (; it; it = it->NextItem) {
        int id = (int)(ULONG)GTMENUITEM_USERDATA(it), on;
        if (it->SubItem) check(it->SubItem);
        if (!(it->Flags & CHECKIT)) continue;
        on = id == ID_RANDOM ? set_random : id == ID_AUTO ? set_auto : id == ID_MANUAL ? !set_auto : id == ID_MIX ? set_mix :
             id >= ID_TYPE ? id - ID_TYPE == set_type : id >= ID_THEME ? id - ID_THEME == set_theme : id - ID_BEAT == set_beat;
        if (on) it->Flags |= CHECKED;
        else it->Flags &= ~CHECKED;
    }
}

static void save_var(const char *name, const char *v)
{
    SetVar((STRPTR)name, (STRPTR)v, strlen(v), GVF_GLOBAL_ONLY | GVF_SAVE_VAR);
}

/* the ticks as things are now, and (by the user's doing) kept for next time */
static void settle(struct Window *w, int keep)
{
    struct Menu *m;
    if (strip) {
        ClearMenuStrip(w);
        for (m = strip; m; m = m->NextMenu) check(m->FirstItem);
        ResetMenuStrip(w, strip);
    }
    if (keep) {
        char v[48];
        sprintf(v, "%d %d %d %d %d %d", set_random, set_type, set_auto, set_theme, set_mix, set_beat);
        save_var(SETVAR, v);
    }
}

static void snapshot(struct Window *w)
{
    char v[48];
    sprintf(v, "%ld %ld %ld %ld", (long)w->LeftEdge, (long)w->TopEdge, (long)w->Width, (long)w->Height);
    save_var(SNAPVAR, v);
}

#ifdef FRACTAL_PPC
/* the next picture, of job_w, begun in the other buffer. NULL, or why not */
static const char *ppc_picture(int theme, int shift, int pulse)
{
    static UBYTE lut1[NLUT];
    struct Shot *s = &shot[cur ^ 1];
    ULONG size;
    int i;
    s->w = pw;
    s->h = ph;
    s->mod = rtg ? pw : (pw + 15) & ~15;
    size = (ULONG)s->mod * ph * (rtg ? 4 : 1);
    if (size > s->size) {
        if (s->mem) shot_free(s->mem);
        s->mem = shot_mem(size);
        s->size = s->mem ? size : 0;
        if (!s->mem) return "out of memory";
    }
    for (i = 0; i < FJOB_LONGS; i++) par[FP_JOB + i] = ((ULONG *)&job)[i];
    par[FP_MAGIC] = FP_VERSION;
    par[FP_TYPE] = job_w.t - ftype;
    par[FP_GW] = job_w.gw;
    par[FP_GH] = job_w.gh;
    par[FP_TURNS] = job_w.turns;
    par[FP_SYM] = job_w.sym;
    par[FP_W] = pw;
    par[FP_H] = ph;
    par[FP_MOD] = s->mod;
    par[FP_DEEP] = rtg != 0;
    par[FP_PSIZE] = psize;
    colours(job_w.t, theme, shift, pulse, fade, par + FP_LUT, lut1);
    if (!rtg) for (i = 0; i < NLUT; i++) par[FP_LUT + i] = lut1[i];
    if (!ppc_start(s->mem, size)) return "the PowerPC stopped answering";
    cur ^= 1;
    pending = 1;
    return NULL;
}
#endif

#ifdef FRACTAL_ARM
/* what the card needs for a picture (arm/awarm.c, big-endian) */
static BOOL arm_picture(struct Window *w, LONG punch, int theme, int shift, int pulse)
{
    static ULONG out[AWF_WORDS];
    int i;
    job_w.v.h = (LONG)((unsigned long long)job_w.v.h * 4096 / punch);
    memset(out, 0, AWF_LUT * 4);
    for (i = 0; i < FJOB_LONGS; i++) out[AWF_JOB + i] = ((ULONG *)&job)[i];
    out[AWF_MAGIC] = AWF_VERSION;
    out[AWF_TYPE] = job_w.t - ftype;
    out[AWF_GW] = job_w.gw;
    out[AWF_GH] = job_w.gh;
    out[AWF_TURNS] = job_w.turns;
    out[AWF_SYM] = job_w.sym;
    colours(job_w.t, theme, shift, pulse, fade, out + AWF_LUT, NULL);
    (void)w;
    return armgfx_start_data(arm, out, sizeof(out), pw, ph);
}
#endif

/* ---- the program ---- */

#include "bigstack.h"

static int real_main(int argc, char **argv)
{
    static char title[2][96];       /* the one showing and the next: Intuition keeps the pointer */
    int tsel = 0;
    APTR vi = NULL;
    LONG sx = -1, sy = -1, sw = 0, sh = 0;
    struct Screen *scr = NULL;
    struct DrawInfo *dri = NULL;
    struct Window *w = NULL;
    BYTE old_pri = 0;
    const char *why = "Starting...", *said = NULL;
    int quit = 0, rc = 20, i, full = 1, drag = 0, dmx = 0, dmy = 0;
    ULONG shift = 0, t_last, t_fps, click_s = 0, click_m = 0;
    LONG punch = 0;                     /* the beat's push in, 0..256 << 8 */
    struct Beat beat;
#ifdef FRACTAL_DSP
    int busy = 1, retry = 0, retries = 0;
#endif
#ifndef FRACTAL_ARM             /* (the ARM draws straight for the screen) */
    int slow = 0, quick = 0;
    ULONG t_draw = 0, cost = 0;
#endif

    memset(&beat, 0, sizeof(beat));
    if (((struct Library *)GfxBase)->lib_Version < 40) return 20;      /* WriteChunkyPixels */
    if (OpenDevice((STRPTR)"timer.device", UNIT_ECLOCK, (struct IORequest *)&treq, 0) != 0) return 20;
    TimerBase = (void *)treq.tr_node.io_Device;
#ifdef __amigaos4__
    ITimer = (void *)GetInterface((struct Library *)TimerBase, "main", 1, NULL);
    if (!ITimer) { CloseDevice((struct IORequest *)&treq); return 20; }
#endif
    rnd = now();
    scr = LockPubScreen(NULL);
    if (!scr) goto out;
#ifndef FRACTAL_ARM
    if (!eng_init()) goto out;
#endif
#ifdef FRACTAL_68K
    if (!has_fpu) max_lz = 4L << 16;    /* the integers' 12 bits don't reach further */
#endif
    dri = GetScreenDrawInfo(scr);
    cmap = scr->ViewPort.ColorMap;
    check_rtg(scr);
    {
        char v[48];
        if (GetVar((STRPTR)SETVAR, (STRPTR)v, sizeof(v), GVF_GLOBAL_ONLY) > 0) {
            int q[6];
            if (sscanf(v, "%d %d %d %d %d %d", &q[0], &q[1], &q[2], &q[3], &q[4], &q[5]) == 6 &&
                q[1] >= 0 && q[1] < NTYPES && q[3] >= 0 && q[3] < NTHEMES && q[5] >= 0 && q[5] < 3) {
                set_random = q[0] != 0; set_type = q[1]; set_auto = q[2] != 0; set_theme = q[3]; set_mix = q[4] != 0; set_beat = q[5];
            }
        }
        if (GetVar((STRPTR)SNAPVAR, (STRPTR)v, sizeof(v), GVF_GLOBAL_ONLY) > 0 &&
            sscanf(v, "%ld %ld %ld %ld", &sx, &sy, &sw, &sh) == 4 &&
            (sx < 0 || sy < 0 || sw < 80 || sh < 60 || sx + sw > scr->Width || sy + sh > scr->Height))
            sx = -1;
    }
    if (set_random && set_auto) { set_type = dice(NTYPES); if (set_mix) set_theme = dice(NTHEMES); }
    new_type(set_type);
    take_pens(set_theme);
    build_menus();
    strcpy(title[0], TITLE);
    w = OpenWindowTags(NULL,
        WA_Title, (ULONG)title[0],
        WA_PubScreen, (ULONG)scr,
        sx >= 0 ? WA_Left : TAG_IGNORE, sx,
        sx >= 0 ? WA_Top : TAG_IGNORE, sy,
        sx >= 0 ? WA_Width : WA_InnerWidth, sx >= 0 ? sw : 288,
        sx >= 0 ? WA_Height : WA_InnerHeight, sx >= 0 ? sh : 200,
        WA_MinWidth, 100, WA_MinHeight, 70,
        WA_MaxWidth, -1, WA_MaxHeight, -1,
        WA_DragBar, TRUE, WA_DepthGadget, TRUE, WA_CloseGadget, TRUE,
        WA_SizeGadget, TRUE, WA_SizeBBottom, TRUE,
        WA_SimpleRefresh, TRUE,
        WA_GimmeZeroZero, TRUE,         /* what is drawn stays inside the borders, whatever the size */
        WA_IDCMP, IDCMP_CLOSEWINDOW | IDCMP_NEWSIZE | IDCMP_REFRESHWINDOW | IDCMP_MENUPICK |
                  IDCMP_MOUSEBUTTONS | IDCMP_VANILLAKEY | IDCMP_RAWKEY,
        TAG_DONE);
    if (!w || !dri) goto out;
    if ((vi = GetVisualInfo(scr, TAG_DONE)) != NULL && (strip = CreateMenus(menus, TAG_DONE)) != NULL) {
        if (LayoutMenus(strip, vi, GTMN_NewLookMenus, TRUE, TAG_DONE)) SetMenuStrip(w, strip);
        else { FreeMenus(strip); strip = NULL; }
    }
    settle(w, 0);
    if (dri->dri_Resolution.X && dri->dri_Resolution.Y) { asp_x = dri->dri_Resolution.X; asp_y = dri->dri_Resolution.Y; }
    SetFont(w->RPort, dri->dri_Font);
    old_pri = SetTaskPri(FindTask(NULL), -1);       /* the music comes first */
    rc = 0;
    t_last = t_fps = t_new = now();
#ifdef FRACTAL_PPC
    points = 8000;
    busy_since = now();
    {
        const char *e = ppc_open();
        if (e) why = e;
        else running = 1;
    }
#endif
#ifdef FRACTAL_ARM
    points = 20000;
    {
        static char err[128];
        if (!rtg) why = "Needs a screen of the ZZ9000 with 15 bits or more";
        else if (!(arm = armgfx_open_app("PROGDIR:ARMFractal.arm", err, sizeof(err)))) why = err;
        else if (!armgfx_screen_ok(arm, w)) {
            why = "This screen isn't on the ZZ9000, or not in 15 bits or more";
            armgfx_close(arm);
            arm = NULL;
        }
    }
#endif

    while (!quit) {
        struct IntuiMessage *im;
        UWORD bass[8];
        ULONG dt;
        int n, pick = -1;               /* a type to go to */
        while ((im = (struct IntuiMessage *)GetMsg(w->UserPort)) != NULL) {
            ULONG class = im->Class, sec = im->Seconds, mic = im->Micros;
            UWORD code = im->Code, qual = im->Qualifier;
            int mx = w->GZZMouseX, my = w->GZZMouseY;
            ReplyMsg((struct Message *)im);
            if (class == IDCMP_CLOSEWINDOW) quit = 1;
            if (class == IDCMP_MENUPICK) {
                while (code != MENUNULL && strip) {
                    struct MenuItem *it = ItemAddress(strip, code);
                    int id;
                    if (!it) break;
                    id = (int)(ULONG)GTMENUITEM_USERDATA(it);
                    code = it->NextSelect;
                    if (id == ID_SNAP) snapshot(w);
                    else if (id == ID_QUIT) quit = 1;
                    else if (id == ID_RANDOM) { set_random = !set_random; if (set_random) { set_auto = 1; pick = dice(NTYPES); } }
                    else if (id == ID_NEXT) pick = set_random ? (int)dice(NTYPES) : (set_type + 1) % NTYPES;
                    else if (id == ID_AUTO) { if (!set_auto) { set_auto = 1; pick = set_type; } }
                    else if (id == ID_MANUAL) set_auto = 0;
                    else if (id == ID_IN) zoom_at(w, 1L << 15, pw / 2, ph / 2);
                    else if (id == ID_OUT) zoom_at(w, -(1L << 15), pw / 2, ph / 2);
                    else if (id == ID_RESET) { by_hand(w); view.x = home.x; view.y = home.y; view.h = home.h; view.rot = 0; lz = 0; }
                    else if (id == ID_MIX) set_mix = !set_mix;
                    else if (id >= ID_TYPE && id < ID_TYPE + NTYPES) { set_random = 0; pick = id - ID_TYPE; }
                    else if (id >= ID_THEME && id < ID_THEME + NTHEMES) { set_theme = id - ID_THEME; set_mix = 0; take_pens(set_theme); }
                    else if (id >= ID_BEAT && id < ID_BEAT + 3) set_beat = id - ID_BEAT;
                    else continue;
                    if (id > ID_QUIT) settle(w, 1);
                }
            }
            if (class == IDCMP_MOUSEBUTTONS) {
                if (code == SELECTDOWN) {
                    if (qual & (IEQUALIFIER_LSHIFT | IEQUALIFIER_RSHIFT)) { zoom_at(w, -(1L << 16), mx, my); click_s = 0; }
                    else if (click_s && DoubleClick(click_s, click_m, sec, mic)) { zoom_at(w, 1L << 16, mx, my); click_s = 0; }
                    else { click_s = sec; click_m = mic; drag = 1; dmx = mx; dmy = my; }
                } else if (code == SELECTUP) drag = 0;
            }
            if (class == IDCMP_RAWKEY) {
                if (code == 0x7a) zoom_at(w, 1L << 14, mx, my);             /* the wheel (NewMouse) */
                if (code == 0x7b) zoom_at(w, -(1L << 14), mx, my);
                if (code == CURSORUP) move_by(w, 0, -ph / 12);
                if (code == CURSORDOWN) move_by(w, 0, ph / 12);
                if (code == CURSORLEFT) move_by(w, -pw / 12, 0);
                if (code == CURSORRIGHT) move_by(w, pw / 12, 0);
            }
            if (class == IDCMP_VANILLAKEY) {
                if (code == '+' || code == '=') zoom_at(w, 1L << 14, pw / 2, ph / 2);
                if (code == '-') zoom_at(w, -(1L << 14), pw / 2, ph / 2);
                if (code == ' ') pick = set_random ? (int)dice(NTYPES) : (set_type + 1) % NTYPES;
                if (code == 27) quit = 1;
            }
            if (class == IDCMP_NEWSIZE) {
                full = 1;
#ifndef FRACTAL_ARM
                psize = 1;
                slow = quick = 0;
#endif
            }
            if (class == IDCMP_REFRESHWINDOW) { BeginRefresh(w); EndRefresh(w, TRUE); full = 1; }
        }
        if (SetSignal(0, 0) & SIGBREAKF_CTRL_C) quit = 1;
        if (quit) break;
        pw = w->GZZWidth;
        ph = w->GZZHeight;
        if (drag && (w->GZZMouseX != dmx || w->GZZMouseY != dmy)) {         /* pulled along */
            move_by(w, dmx - w->GZZMouseX, dmy - w->GZZMouseY);
            dmx = w->GZZMouseX;
            dmy = w->GZZMouseY;
        }

        /* AmiWave: the music, and whether it wants the DSP */
#ifdef FRACTAL_DSP
        n = ask_amiwave(dev_open, bass);
#else
        n = ask_amiwave(0, bass);
#endif
        for (i = 0; i < n; i++) if (beat_feed(&beat, bass[i])) punch = 256 << 8;
        dt = since(t_last);
        t_last = now();
        if (dt > 2000) dt = 2000;
        if (!aw_playing) {
            beat.level -= beat.level / 8;
            beat.pulse = beat.pulse * 7 / 8;
        }
#ifdef FRACTAL_DSP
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
                else { retries = 0; step = 1000; pending = 0; half = 0; busy_t = 0; busy_since = now(); }
                /* AmiWave's visualiser lets go of the DSP as soon as it hears of us */
                retry = ++retries < 20 ? 10 : 100;
            }
        }
#endif

        /* the movement: always slowly on, faster with the music */
        if (set_auto) th += dt * (12 + beat.level / 8);
        shift += dt * (1 + beat.level / 64 + (beat.pulse << set_beat) / 48);
        punch -= punch / 64 * (LONG)(dt > 1500 ? 1500 : dt) / 32;
        if (punch < 0) punch = 0;
        fly(dt, &beat);

        /* random: another one when this has been seen, on a beat if there are any */
        if (set_random && set_auto && pick < 0 && next_type < 0 &&
            (ftype[set_type].flags & F_POINT ? flying == 2 : age > 250000) &&
            (!aw_playing || beat.since < 3 || age > 600000)) {
            pick = dice(NTYPES - 1);
            if (pick >= set_type) pick++;
        }
        if (pick >= 0) next_type = pick;
        if (next_type >= 0) {               /* dark, the next, light */
            fade -= (int)dt / 12;
            if (fade <= 0 || !have_picture) {
                fade = 0;
                new_type(next_type);
                next_type = -1;
                if (set_random && set_mix) { set_theme = (set_theme + 1 + dice(NTHEMES - 1)) % NTHEMES; take_pens(set_theme); }
                settle(w, 0);
            }
        } else if (fade < 256
#ifndef FRACTAL_WHOLE
                   && pic_w.t == &ftype[set_type]
#endif
                  ) { fade += (int)dt / 12; if (fade > 256) fade = 256; }

        {
        LONG zoom = !set_auto ? 4096 : 4096 + (set_beat == 2 ? punch / 64 : set_beat ? punch / 128 : punch / 320);
#ifdef FRACTAL_ARM
        if (arm && pw >= 16 && ph >= 16) {
            ULONG t0 = now();
            if (pw > 2048 || ph > 1536) why = "The window is too big";
            /* the beat's push in: a smaller view */
            {
                struct FView keep = view;
                view.h = (LONG)((unsigned long long)view.h * 4096 / zoom);
                make_work(&beat);
                view = keep;
            }
            job.seq = ++seq;
            if (!arm_picture(w, 4096, set_theme, (int)(shift >> 8), (int)beat.pulse) || !armgfx_finish(arm, w, 0, 0)) {
                armgfx_close(arm);
                arm = NULL;
                have_picture = 0;
                why = "The ZZ9000's ARM stopped answering";
            } else {
                budget(since(t0), 300, 8000, (LONG)GW_MAX * GH_MAX);
                have_picture = 1;
                frames++;
            }
        }
#elif defined(FRACTAL_PPC)
        /* up to 25 pictures a second, and never more than some 40 % of the 68k */
        if (running && pw >= 16 && ph >= 16 && pw <= 4096 && ph <= 4096 &&
            since(t_draw) >= 300 && since(t_draw) >= cost * 5 / 2) {
            const struct Shot *s = NULL;
            const char *e = NULL;
            ULONG waited = 0;
            t_draw = now();
            if (pending) {
                ULONG t0 = now();
                if (!ppc_wait()) e = "the PowerPC stopped answering";
                waited = since(t0);
                pending = 0;
                s = &shot[cur];
#ifdef NATIVE
                budget(took, 110, 4000, (LONG)GW_MAX * GH_MAX);        /* (the same processor does the rest) */
#else
                budget(took, 250, 4000, (LONG)GW_MAX * GH_MAX);
#endif
                /* a big window on a slower card: bigger pixels */
                if (took > 500 && points <= 4000 && psize < 3) { if (++slow >= 8) { psize++; slow = 0; } }
                else slow = 0;
                if (psize > 1 && took < 150) { if (++quick >= 25) { psize--; quick = 0; } }
                else quick = 0;
            }
            if (!e) {
                struct FView keep = view;       /* the beat's push in: a smaller view */
                view.h = (LONG)((unsigned long long)view.h * 4096 / zoom);
                make_work(&beat);
                view = keep;
                job.seq = ++seq;
                e = ppc_picture(set_theme, (int)(shift >> 8), (int)beat.pulse);
            }
            if (s && !e && s->w == pw && s->h == ph) {
                if (rtg) cgx_write(s->mem, s->mod * 4, w->RPort, 0, 0, pw, ph);
                else WriteChunkyPixels(w->RPort, 0, 0, pw - 1, ph - 1, s->mem, s->mod);
                have_picture = 1;
                frames++;
            }
            if (e) { running = 0; have_picture = 0; said = NULL; why = e; }
            {
                ULONG t = since(t_draw);
                cost = (cost * 3 + (t > waited ? t - waited : 0)) / 4;
            }
        }
#else
        /* the grids: the next one, then a look at the one that is done */
        if (running) {
            if (!pending) { make_work(&beat); eng_start(); }
            else {
                int got = eng_poll();
                if (got > 0) {
                    struct Work done = job_w;
                    const ULONG *in = eng_answer();
                    make_work(&beat);
                    eng_start();
                    take_work(in, &done);
                }
#ifdef FRACTAL_DSP
                else if (got < 0) {
                    dsp_close();
                    pending = 0;
                    busy = 1;
                    retry = 50;
                    why = "the DSP stopped, trying again";
                }
#endif
            }
        }

        /* the picture: up to 25 a second, and never more than some 40 % of
           the 68k; where the pixels take too long, bigger ones */
        if (have_picture) {
            ULONG t_since = since(t_draw);
            if (t_since >= 390 && t_since >= cost * 5 / 2) {
                ULONG t = since(t_new);
                LONG calc;
                t_draw = now();
                if (t >= step) { t = 256; frac.was = frac.now; }
                else t = t * 256 / step;
                calc = draw(w, pic_w.t == &ftype[set_type] ? &view : &pic_w.v, (int)t, zoom, set_theme, (int)(shift >> 8),
                            (int)beat.pulse, fade);
                cost = (cost * 3 + since(t_draw)) / 4;
                if (calc < 0) break;            /* no memory */
                /* 25 ms is fine for single pixels, 35 for 2 x 2, 50 for 3 x 3 */
                if (calc > (psize == 1 ? 250 : psize == 2 ? 350 : 500) && psize < 4) { if (++slow >= 8) { psize++; slow = 0; } }
                else slow = 0;
                if (psize > 1 && calc * psize * psize / ((psize - 1) * (psize - 1)) < (psize == 2 ? 200 : psize == 3 ? 280 : 400)) {
                    if (++quick >= 25) { psize--; quick = 0; }
                } else quick = 0;
            }
        }
#endif
        }
        if (!have_picture && (full || why != said)) {
            say(w, dri->dri_Pens, why);
            said = why;
        }
        full = 0;

        if (since(t_fps) >= 10000) {            /* the title, once a second */
            char *s = title[tsel ^ 1];
            ULONG t = since(t_fps);
            const char *name = ftype[set_type].name;
            char closer[24];
            int on;
#ifdef FRACTAL_ARM
            on = arm != NULL;
#else
            on = running;
#endif
            t_fps = now();
            closer[0] = 0;
            if (!set_auto && view.h > 0 && home.h / view.h >= 2) sprintf(closer, " %ldx closer", (long)(home.h / view.h));
            if (on) sprintf(s, TITLE ": %s%s, %dx%d, %ld/s%s", name, closer, job_w.gw, job_w.gh, (long)((frames * 10000L + t / 2) / t),
#ifdef FRACTAL_68K
                            has_fpu ? " (FPU)" : "");
#else
                            "");
#endif
            else sprintf(s, TITLE ": %s", why);
#if defined(FRACTAL_DSP) || defined(FRACTAL_PPC)
            eng_meter(name);
#endif
            frames = 0;
            if (strcmp(s, title[tsel])) { tsel ^= 1; SetWindowTitles(w, (STRPTR)s, (STRPTR)-1); }
        }
        Delay(1);
    }
    SetTaskPri(FindTask(NULL), old_pri);

out:
#ifdef FRACTAL_ARM
    if (arm) armgfx_close(arm);
#else
    eng_exit();
#ifndef FRACTAL_PPC
    if (pix) FreeVec(pix);
#endif
#endif
    leave_amiwave();
    if (strip) { ClearMenuStrip(w); FreeMenus(strip); }
    if (vi) FreeVisualInfo(vi);
    if (w) CloseWindow(w);
    drop_pens();
#ifdef __amigaos4__
    if (ICyberGfx) DropInterface((struct Interface *)ICyberGfx);
    if (ITimer) DropInterface((struct Interface *)ITimer);
#endif
    if (CyberGfxBase) CloseLibrary(CyberGfxBase);
    if (dri) FreeScreenDrawInfo(scr, dri);
    if (scr) UnlockPubScreen(NULL, scr);
    CloseDevice((struct IORequest *)&treq);
    (void)version;
    return rc;
}

AW_MAIN(real_main)
