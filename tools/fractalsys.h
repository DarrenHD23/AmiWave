/*
 * The Fractals and DSP Galaxy - what they share: the clock, the DSP (Thomas
 * Winischhofer's dsp3210.device and .library), AmiWave's beat and who has the
 * DSP, the screen, the load for the monitors, the small things of the window.
 * Part of fractals.c and galaxy.c. Before it: TITLE, SNAPVAR, SETVAR and, with
 * FRACTAL_DSP, MODNAME (the DSP program), DSP_ENTRY and struct DSP_JOB.
 */
#ifndef AW_FRACTALSYS_H
#define AW_FRACTALSYS_H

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
static volatile struct DSP_JOB *fin;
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
        module = DSPLoadModChip("PROGDIR:" MODNAME, &symtab, req->io_Unit);
        if ((ULONG)module & 1) { module = NULL; why = "can't load " MODNAME; }
    }
    if (why || !module) { dsp_close(); return why ? why : "can't load " MODNAME; }
    entry = DSPFindSymbol(&symtab, DSP_ENTRY);
    in = DSPFindSymbol(&symtab, "data_input");
    out = DSPFindSymbol(&symtab, "data_output");
    if (!entry || !in || !out) { dsp_close(); return MODNAME " is damaged"; }
    fin = (struct DSP_JOB *)in;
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
#ifdef FRACTAL_DSP
static int had_dsp;
static const char *aw_uses = "AmiWave is using the DSP";
#endif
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
        /* (only who has it says so and takes it back: there may be two of us) */
        if (have_dsp) m->guest_dsp = had_dsp = 1;
        else if (had_dsp) m->guest_dsp = had_dsp = 0;
        aw_wants = m->dsp_wanted != 0;
        aw_uses = m->version >= 6 && m->mhi_dsp ? "AmiWave is using the DSP (dsp3210mpeg)" :
                  m->dec_pct >= 0 ? "AmiWave is using the DSP (68k+DSP)" : "AmiWave is using the DSP";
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
    if (m) { if (had_dsp) m->guest_dsp = 0; m->guest_beat = 0; }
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

/* ---- pens ---- */

static struct ColorMap *cmap;

static LONG pen_for(ULONG c)
{
    return ObtainBestPen(cmap, (c >> 16 & 255) * 0x01010101UL, (c >> 8 & 255) * 0x01010101UL, (c & 255) * 0x01010101UL,
                         OBP_Precision, PRECISION_IMAGE, OBP_FailIfBad, FALSE, TAG_DONE);
}

/* ---- the window ---- */

static int pw, ph;                      /* its inside */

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


#endif
