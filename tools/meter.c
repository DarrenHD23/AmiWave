/*
 * DSP Monitor / ARM Monitor / PPC Monitor / FPGA Temp Monitor - small meters
 * in the spirit of IdleWOS.
 *
 *   DSPMonitor: the AA3000+'s DSP3210. How busy AmiWave keeps it (AmiWave
 *             publishes the frames it hands the DSP and how long one takes);
 *             "in use" when another program has the DSP.
 *   ARMMonitor: the ZZ9000's app core (BlitterStudio firmware 3): the CPU time
 *             of every ARM app on the card, from aar.library.
 *   PPCMonitor: the PowerPC: AmiWave's decoding and drawing there (WarpOS on
 *             a CyberStorm or Blizzard PPC; on AmigaOS 4 and MorphOS, AmiWave
 *             itself runs on it). AmiWave publishes the shares.
 *   FPGATempMonitor: the core temperature of the Z3660's FPGA, and the
 *             68060's, as its ZTop shows them: the card measures them and
 *             has them in registers.
 *
 * Built from this file with -DMETER_DSP, -DMETER_ARM, -DMETER_PPC or
 * -DMETER_TEMP.
 * Start from Workbench or a Shell; close the window to quit.
 */
#include <exec/types.h>
#include "awversion.h"
#include <exec/memory.h>
#include <exec/execbase.h>
#include <dos/dostags.h>
#include <dos/var.h>
#include <libraries/gadtools.h>
#include <proto/gadtools.h>
#include <dos/dos.h>
#include <intuition/intuition.h>
#include <intuition/screens.h>
#include <graphics/gfxmacros.h>
#include <graphics/gfxbase.h>
#include <proto/exec.h>
#include <proto/dos.h>
#include <proto/intuition.h>
#include <proto/graphics.h>
#include <proto/layers.h>
#include <graphics/regions.h>
#include <string.h>
#include <stdlib.h>
#include <stdio.h>
#include "meter.h"

#if !defined(__mc68000__)
#include <cybergraphx/cybergraphics.h>
#include <proto/cybergraphics.h>
#endif

#ifdef METER_ARM
#include <proto/aar.h>
#include <libraries/aar_zz9000.h>
struct Library *AARBase;
static aar_client_ext_zz9000 *ext;
#define TITLE "ARM Monitor"
#define VERNAME "ARMMonitor"
#define SNAPVAR "AmiWave/ARMMonitor.win"
#elif defined(METER_PPC)
#define TITLE "PPC Monitor"
#define VERNAME "PPCMonitor"
#define SNAPVAR "AmiWave/PPCMonitor.win"
#elif defined(METER_TEMP)
#include <libraries/configvars.h>
#define TITLE "FPGA Temp Monitor"
#define VERNAME "FPGATempMonitor"
#define SNAPVAR "AmiWave/FPGATempMonitor.win"
#else
#define TITLE "DSP Monitor"
#define VERNAME "DSPMonitor"
#define SNAPVAR "AmiWave/DSPMonitor.win"
#endif

static const char version[] __attribute__((used)) = AW_VERSTAG(VERNAME) " part of AmiWave";

#define HIST 640                /* seconds kept: as wide as the window can show */
#ifdef METER_TEMP
/* a temperature: in tenths of a degree above T_BASE, the graph's bottom */
#define T_BASE 200              /* 20.0 C */
#define T_SPAN 800              /* up to 100.0 C */
#define T_GREEN 400             /* green up to here, red from T_RED on, whatever the scale */
#define T_RED   850
static UWORD hist[HIST];
static int t_high, t_low;       /* since the start; 0 none yet */
#else
static UBYTE hist[HIST];
#endif
static char label[32];           /* who is using it, top left beside the figure */
static int source;               /* what the figures are of: the graph starts again when it changes */
static int scale = 100;          /* the graph's top, in %: fitted to what it shows */
static int hpos;

static ULONG now_ms(void)
{
    struct DateStamp ds;
    DateStamp(&ds);
    return (ULONG)ds.ds_Minute * 60000UL + (ULONG)ds.ds_Tick * 20UL;   /* wraps daily: fine for deltas */
}

/* ---- what to show: pct 0..100, or -1 for "busy, unknown"; text ---- */

#ifdef METER_DSP
static ULONG last_frames, last_ms;

/* dsp3210mpeg's own meter: when it starts decoding, it looks for a task
   called "DSPmeter" and gives its DSP program that task's tc_UserData as
   the address of a counter, which the DSP counts up in its idle loop. Idle
   counting at its fastest is 0 % busy; not counting at all is 100 %. So a
   small task of that name holds a counter for it (from the next track
   dsp3210mpeg starts). The counter is never freed: the DSP may still be
   counting into it after DSP Monitor has gone. */
static volatile ULONG *mpeg_count;
static struct Task *meter_task;
static volatile int meter_quit;
static ULONG mpeg_last, mpeg_max;          /* the last count, the fastest idle rate (per s) */
static int mpeg_seen;

static void meter_task_entry(void)
{
    while (!meter_quit) Wait(SIGBREAKF_CTRL_C);
    Forbid();
    meter_task = NULL;                     /* (Forbid holds until it is gone) */
}

static void mpeg_meter_start(void)
{
    struct Process *p;
    if (FindTask((STRPTR)"DSPmeter")) return;          /* someone has one already */
    mpeg_count = AllocMem(8, MEMF_CHIP | MEMF_PUBLIC | MEMF_CLEAR);
    if (!mpeg_count) return;
    {   /* the idle rate measured before */
        char v[16];
        if (GetVar((STRPTR)"AmiWave/DSPMeterIdle", (STRPTR)v, sizeof(v), GVF_GLOBAL_ONLY) > 0)
            mpeg_max = (ULONG)atol(v);
    }
    meter_quit = 0;
    Forbid();
    p = CreateNewProcTags(NP_Entry, (ULONG)meter_task_entry, NP_Name, (ULONG)"DSPmeter",
                          NP_Priority, -1, NP_StackSize, 4096, TAG_DONE);
    if (p) {
        p->pr_Task.tc_UserData = (APTR)mpeg_count;
        meter_task = &p->pr_Task;
    }
    Permit();
}

static void mpeg_meter_stop(void)
{
    if (!meter_task) return;
    meter_quit = 1;
    Signal(meter_task, SIGBREAKF_CTRL_C);
    while (meter_task) Delay(1);
}

/* how busy dsp3210mpeg keeps the DSP, from its idle count; -1 if unknown */
static int mpeg_pct(ULONG dt)
{
    ULONG c, rate;
    if (!mpeg_count || !dt) return -1;
    CacheClearE((APTR)mpeg_count, 4, CACRF_ClearD);
    c = *mpeg_count;
    if (c != mpeg_last) mpeg_seen = 1;
    rate = (ULONG)((unsigned long long)(c - mpeg_last) * 1000 / dt);
    mpeg_last = c;
    if (!mpeg_seen) return -1;
    if (rate > mpeg_max) {
        /* the fastest idle count is only seen with the DSP doing nothing
           (a pause): kept in ENV: and ENVARC: so it holds next time too */
        char v[16];
        int save = rate > mpeg_max + mpeg_max / 20;
        mpeg_max = rate;
        if (save && dt >= 800) {
            sprintf(v, "%lu", (unsigned long)mpeg_max);
            SetVar((STRPTR)"AmiWave/DSPMeterIdle", (STRPTR)v, strlen(v), GVF_GLOBAL_ONLY | GVF_SAVE_VAR);
        }
    }
    if (!mpeg_max) return -1;
    return 100 - (int)((unsigned long long)rate * 100 / mpeg_max);
}
static int measure(char *text)
{
    struct Device *dev;
    struct AWMeter *m;
    ULONG opens = 0, active = 0, frames = 0, us = 0, ms = now_ms(), dt, mpeg = 0, mode = 0;
    LONG dec = -1;
    int pct = 0, mp;

    Forbid();
    dev = (struct Device *)FindName(&SysBase->DeviceList, (STRPTR)"dsp3210.device");
    if (dev) opens = dev->dd_Library.lib_OpenCnt;
    /* dsp3210mpeg's player task: the DSP is decoding MP3 */
    mpeg = FindTask((STRPTR)"DSP3210PlayTask") != NULL;
    m = (struct AWMeter *)FindSemaphore((STRPTR)AW_METER_NAME);
    if (m && m->version >= 1) { active = m->dsp_active; frames = m->dsp_frames; us = m->dsp_us_per_frame; }
    if (m && m->version >= 2) { dec = m->dec_pct; mode = m->dec_mode; }
    Permit();

    dt = ms - last_ms;
    label[0] = 0;
    source = 0;
    mp = mpeg_pct(dt);              /* every time: its idle count calibrates it */
    if (!dev) { strcpy(text, "No DSP3210 driver"); pct = 0; }
    else if (active) {
        ULONG f = frames - last_frames;
        if (dt && us) pct = (int)((unsigned long long)f * us / 10UL / dt);
        if (pct > 100) pct = 100;
        strcpy(label, "AmiWave");
        source = 1;
        if (!f) strcpy(text, "DSP visualiser: idle");      /* loaded, but nothing to show (visualiser off, paused) */
        else if (us) sprintf(text, "DSP visualiser (%lu us/frame)", (unsigned long)us);
        else strcpy(text, "DSP visualiser: measuring...");
    } else if (dec >= 0) {
        pct = dec > 100 ? 100 : (int)dec;
        strcpy(label, "AmiWave");
        source = 2 + (int)mode;
        sprintf(text, "DSP MP3 %s%s", mode & AW_DEC_IMDCT ? "Decoding" : "Synthesis",
                mode & AW_DEC_HALF ? " (half quality)" : "");
    } else if (mpeg) {
        strcpy(label, "dsp3210mpeg");
        source = 10;
        pct = mp;
        if (pct >= 0) strcpy(text, "Decoding MP3 (dsp3210mpeg, approx.)");
        else if (mpeg_count) strcpy(text, "Decoding MP3 (dsp3210mpeg: from the next track)");
        else strcpy(text, "Decoding MP3 (dsp3210mpeg)");
    }
    else if (opens) { strcpy(text, "In use by another program"); pct = -1; }
    else strcpy(text, "Idle");
    last_frames = frames;
    last_ms = ms;
    return pct;
}
#endif

#ifdef METER_ARM
static ULONG last_cpu, last_ms;
static int first = 1;
static int measure(char *text)
{
    AARZZ9000List info;
    ULONG cursor = 0, cpu = 0, ms = now_ms(), dt, apps = 0, aw = 0, best = 0;
    char top[24] = "";
    int pct = 0;

    label[0] = 0;
    source = 0;
    if (!ext || !ext->list) { strcpy(text, "No ZZ9000 app runtime"); return 0; }
    for (;;) {
        memset(&info, 0, sizeof(info));
        info.size = sizeof(info);
        if (ext->list(cursor, &info) != 1) break;
        cpu += info.cpu_ms;
        apps++;
        if (!strcmp((char *)info.name, "AmiWave")) aw = 1;
        if (info.cpu_ms >= best) { best = info.cpu_ms; strncpy(top, (char *)info.name, 20); top[20] = 0; }
        cursor = info.index + 1;
        if (apps > 64) break;
    }
    dt = ms - last_ms;
    if (!first && dt && cpu >= last_cpu) pct = (int)((cpu - last_cpu) * 100UL / dt);
    if (pct > 100) pct = 100;
    first = 0;
    last_cpu = cpu;
    last_ms = ms;
    /* as DSP Monitor: who at the top left (AmiWave, else the busiest app),
       what on the bottom line */
    if (aw) strcpy(label, "AmiWave");
    else if (apps && top[0]) strcpy(label, top);
    source = aw ? 1 : apps ? 2 : 0;
    if (!apps) strcpy(text, "No ARM apps running");
    else sprintf(text, "ZZ9000 ARM: %lu app%s running", (unsigned long)apps, apps == 1 ? "" : "s");
    return pct;
}
#endif

#ifdef METER_PPC
static int measure(char *text)
{
    struct AWMeter *m;
    LONG dec = -1, draw = -1;
    ULONG native = 0, ver = 0;
    int pct = 0;
    Forbid();
    m = (struct AWMeter *)FindSemaphore((STRPTR)AW_METER_NAME);
    if (m) {
        ver = m->version;
        if (ver >= 3) { dec = m->ppc_dec_pm; draw = m->ppc_draw_pm; native = m->ppc_native; }
    }
    Permit();
    label[0] = 0;
    source = 0;
    if (!m) { strcpy(text, "AmiWave isn't running"); return 0; }
    if (ver < 3) { strcpy(text, "Needs a newer AmiWave"); return 0; }
    if (dec < 0 && draw < 0) {
#ifdef __mc68000__
        strcpy(text, FindName(&SysBase->LibList, (STRPTR)"warp.library") ?
               "Idle: AmiWave isn't using the PPC" : "Idle (no WarpOS)");
#else
        strcpy(text, "Idle");
#endif
        return 0;
    }
    strcpy(label, "AmiWave");
    source = 1 + (dec >= 0) + 2 * (draw >= 0);
    pct = (int)(((dec > 0 ? dec : 0) + (draw > 0 ? draw : 0) + 5) / 10);
    if (pct > 100) pct = 100;
    /* the bottom line: what the PPC is doing, each share to a tenth */
    if (dec >= 0 && draw >= 0)
        sprintf(text, "PPC MP3 decoding %ld.%ld%%, drawing %ld.%ld%%",
                (long)(dec / 10), (long)(dec % 10), (long)(draw / 10), (long)(draw % 10));
    else if (dec >= 0)
        sprintf(text, "PPC MP3 decoding %ld.%ld%%", (long)(dec / 10), (long)(dec % 10));
    else
        sprintf(text, native ? "Drawing %ld.%ld%%" : "PPC drawing %ld.%ld%%", (long)(draw / 10), (long)(draw % 10));
    return pct;
}
#endif

#ifdef METER_TEMP
#define Z3660_MANU 0x144B
#define Z3660_PROD 1
#define Z3660_FIXED 0x10000000UL        /* where it is with its autoconfig off */
#define Z_FW_VERSION  0x1A0             /* major in the bits from 8 up: 1 */
#define Z_TEMPERATURE 0x1D4             /* tenths of a degree C */
#define Z_060_TEMP    0x22C             /* hundredths: the 68060's own thermal resistor, as calibrated in
                                           the card's settings; 0 or 200 C: no sensible reading */
static volatile UBYTE *zregs;

static struct ConfigDev *find_config_dev(struct Library *base, struct ConfigDev *old, LONG manu, LONG prod)
{
    register struct ConfigDev *d0 __asm("d0") = (struct ConfigDev *)manu;
    register LONG d1 __asm("d1") = prod;
    register struct ConfigDev *a0 __asm("a0") = old;
    register struct Library *a6 __asm("a6") = base;
    __asm volatile ("jsr a6@(-72:W)" : "+r"(d0), "+r"(d1), "+r"(a0) : "r"(a6) : "a1", "cc", "memory");
    return d0;
}

static ULONG zreg(ULONG off) { return *(volatile ULONG *)(zregs + off); }

/* is some Z3660 driver loaded? */
static int z3660_software(struct List *l)
{
    struct Node *n;
    for (n = l->lh_Head; n->ln_Succ; n = n->ln_Succ)
        if (n->ln_Name && (n->ln_Name[0] | 0x20) == 'z' && !strncmp(n->ln_Name + 1, "3660", 4)) return 1;
    return 0;
}

/* the card, from the list of expansion boards. With its autoconfig switched
   off it isn't there; it is at a fixed address then, but that is only
   looked at when a Z3660 driver is loaded: on another Amiga there may be
   nothing at all at that address, or something else */
static void z3660_find(void)
{
    struct Library *exp = OpenLibrary((STRPTR)"expansion.library", 0);
    struct ConfigDev *cd = NULL;
    if (exp) {
        cd = find_config_dev(exp, NULL, Z3660_MANU, Z3660_PROD);
        CloseLibrary(exp);
    }
    if (cd) zregs = (volatile UBYTE *)cd->cd_BoardAddr;
    else {
        int there;
        Forbid();
        there = z3660_software(&SysBase->DeviceList) || z3660_software(&SysBase->LibList) ||
                z3660_software(&SysBase->ResourceList);
        Permit();
        if (there) zregs = (volatile UBYTE *)Z3660_FIXED;
    }
    if (zregs && zreg(Z_FW_VERSION) >> 8 != 1) zregs = NULL;    /* as ZTop checks it */
}

/* tenths of a degree C, or -1; the 68060's in the text */
static int measure(char *text)
{
    ULONG t, c;
    char cpu[12];
    label[0] = 0;
    source = 0;
    if (!zregs) { strcpy(text, "No Z3660 found"); return -1; }
    strcpy(label, "Z3660");
    t = zreg(Z_TEMPERATURE);
    if (t == 0 || t > 1500) { strcpy(text, "No reading from the card"); return -1; }
    if (!t_high || (int)t > t_high) t_high = (int)t;
    if (!t_low || (int)t < t_low) t_low = (int)t;
    c = (zreg(Z_060_TEMP) + 5) / 10;
    if (c == 0 || c >= 2000) strcpy(cpu, "--");
    else sprintf(cpu, "%d.%d\260C", (int)(c / 10), (int)(c % 10));
    sprintf(text, "68060 %s, FPGA %d.%d to %d.%d", cpu, t_low / 10, t_low % 10, t_high / 10, t_high % 10);
    return (int)t;
}

static int t_column(int t)
{
    if (t < 0) return 0;                /* no reading: no column */
    t -= T_BASE;
    return t < 1 ? 1 : t > T_SPAN ? T_SPAN : t;
}
#endif

/* ---- drawing ---------------------------------------------------------- */

/* the colour for height i of n in the graph, 0..4096 along the ramp: the
   whole ramp over the scale, so a light load still shows green to red; a
   temperature has its own colour whatever the scale */
static int heat(int i, int n)
{
#ifdef METER_TEMP
    int t = T_BASE + (n > 1 ? i * scale / (n - 1) : 0);
    if (t <= T_GREEN) return 0;
    if (t >= T_RED) return 4096;
    return (t - T_GREEN) * 4096 / (T_RED - T_GREEN);
#else
    return i * 4096 / (n > 1 ? n - 1 : 1);
#endif
}

/* the colours: a ramp from deep blue (low) through cyan, green and yellow
   to red (high), and a dark ground for the graph. Pens from the screen
   (ObtainBestPen); where it has none to spare, the screen's own pens. */
#define NRAMP 12
static struct ColorMap *cmap;
static LONG ramp[NRAMP], ground = -1, grid = -1;
static int have_ramp;

static ULONG c32(int v) { return (ULONG)v * 0x01010101UL; }

static void get_pens(struct Screen *scr)
{
    static const UBYTE key[4][3] = {           /* green, yellow, orange, red */
        { 0x30, 0xd0, 0x40 }, { 0xff, 0xe0, 0x20 }, { 0xff, 0x90, 0x10 }, { 0xff, 0x28, 0x20 } };
    int i;
    cmap = scr->ViewPort.ColorMap;
    if (((struct Library *)GfxBase)->lib_Version < 39 || !cmap) return;
    have_ramp = 1;
    for (i = 0; i < NRAMP; i++) {
        int seg = i * 3 / (NRAMP - 1), f;
        int r, g, b;
        if (seg > 2) seg = 2;
        f = i * 3 * 256 / (NRAMP - 1) - seg * 256;
        r = key[seg][0] + (key[seg + 1][0] - key[seg][0]) * f / 256;
        g = key[seg][1] + (key[seg + 1][1] - key[seg][1]) * f / 256;
        b = key[seg][2] + (key[seg + 1][2] - key[seg][2]) * f / 256;
        ramp[i] = ObtainBestPen(cmap, c32(r), c32(g), c32(b), OBP_Precision, PRECISION_IMAGE, TAG_DONE);
        if (ramp[i] < 0) have_ramp = 0;
    }
    ground = ObtainBestPen(cmap, c32(0x10), c32(0x14), c32(0x28), OBP_Precision, PRECISION_IMAGE, TAG_DONE);
    grid = ObtainBestPen(cmap, c32(0x30), c32(0x38), c32(0x60), OBP_Precision, PRECISION_IMAGE, TAG_DONE);
}

static void free_pens(void)
{
    int i;
    if (!cmap || ((struct Library *)GfxBase)->lib_Version < 39) return;
    for (i = 0; i < NRAMP; i++) if (ramp[i] >= 0) ReleasePen(cmap, ramp[i]);
    if (ground >= 0) ReleasePen(cmap, ground);
    if (grid >= 0) ReleasePen(cmap, grid);
}

static void bevel(struct RastPort *rp, UWORD *pens, int x0, int y0, int x1, int y1, int in)
{
    SetAPen(rp, pens[in ? SHADOWPEN : SHINEPEN]);
    Move(rp, x0, y1); Draw(rp, x0, y0); Draw(rp, x1, y0);
    SetAPen(rp, pens[in ? SHINEPEN : SHADOWPEN]);
    Move(rp, x1, y0 + 1); Draw(rp, x1, y1); Draw(rp, x0 + 1, y1);
}

/* the ramp's colour for a level 0..n-1 of n */
static void ramp_pen(struct RastPort *rp, UWORD *pens, int level, int n)
{
    int k = n > 1 ? level * (NRAMP - 1) / (n - 1) : 0;
    if (k > NRAMP - 1) k = NRAMP - 1;
    if (k < 0) k = 0;
    SetAPen(rp, have_ramp ? (ULONG)ramp[k] : pens[FILLPEN]);
}

/* ---- RTG screens of 15 bits or more: the graph drawn as true-colour
   pixels, a smooth ramp, with one WritePixelArray ---- */
struct Library *CyberGfxBase;
#ifdef __amigaos4__
struct CyberGfxIFace *ICyberGfx;
#endif
static ULONG *pix;
static int pix_w, pix_h, rtg;

#if !defined(__mc68000__)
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

static void check_rtg(struct Screen *scr)
{
    CyberGfxBase = OpenLibrary((STRPTR)"cybergraphics.library", 40);
#ifdef __amigaos4__
    if (CyberGfxBase) ICyberGfx = (struct CyberGfxIFace *)GetInterface(CyberGfxBase, "main", 1, NULL);
    if (!ICyberGfx) return;
#endif
    if (CyberGfxBase && cgx_attr(scr->RastPort.BitMap, CYBRMATTR_ISCYBERGFX) &&
        cgx_attr(scr->RastPort.BitMap, CYBRMATTR_DEPTH) >= 15) rtg = 1;
}

/* 0xAARRGGBB on the ramp, t = 0..4096: green, yellow, orange, red */
static ULONG ramp_rgb(int t)
{
    static const UBYTE key[4][3] = {           /* green, yellow, orange, red */
        { 0x30, 0xd0, 0x40 }, { 0xff, 0xe0, 0x20 }, { 0xff, 0x90, 0x10 }, { 0xff, 0x28, 0x20 } };
    int u = t * 3, seg = u >> 12, f;
    if (seg > 2) seg = 2;
    f = u - (seg << 12);
    return (ULONG)(key[seg][0] + (key[seg + 1][0] - key[seg][0]) * f / 4096) << 16 |
           (ULONG)(key[seg][1] + (key[seg + 1][1] - key[seg][1]) * f / 4096) << 8 |
           (ULONG)(key[seg][2] + (key[seg + 1][2] - key[seg][2]) * f / 4096);
}

static ULONG lighter(ULONG c)
{
    ULONG r = (c >> 16) & 255, g = (c >> 8) & 255, b = c & 255;
    r += (255 - r) / 2; g += (255 - g) / 2; b += (255 - b) / 2;
    return r << 16 | g << 8 | b;
}

/* the graph inside its bevel, as pixels: returns FALSE if there is no memory */
static BOOL graph_rtg(struct RastPort *rp, int x0, int y0, int w, int h)
{
    int x, y, n;
    if (w <= 0 || h <= 0) return TRUE;
    if (!pix || w != pix_w || h != pix_h) {
        if (pix) FreeVec(pix);
        pix = AllocVec((ULONG)w * h * 4, MEMF_ANY);
        pix_w = w; pix_h = h;
        if (!pix) return FALSE;
    }
    for (y = 0; y < h; y++) {               /* the ground: dark navy, a little lighter at the bottom */
        ULONG c = 0x0c1020 + (ULONG)(y * 0x0c / h) * 0x010101, *p = pix + y * w;
        if (y == h / 4 || y == h / 2 || y == h * 3 / 4) c = 0x283458;
        for (x = 0; x < w; x++) p[x] = c;
    }
    n = w > HIST ? HIST : w;
    for (x = 0; x < n; x++) {
        int k = (hpos - n + x + HIST * 4) % HIST, v = hist[k] > scale ? scale : hist[k];
        int top = (h - 1) * v / scale, i, cx = w - n + x;
        for (i = 0; i <= top && hist[k]; i++) {
            ULONG c = ramp_rgb(heat(i, h));
            pix[(h - 1 - i) * w + cx] = i == top ? lighter(c) : c;
        }
    }
    cgx_write(pix, w * 4, rp, x0, y0, w, h);
    return TRUE;
}

static int full_redraw = 1;

/* a column's height for a load v in a graph gh high, at the scale */
static int col_h(int v, int gh)
{
    return (gh - 1) * (v > scale ? scale : v) / scale;
}

/* the scale: the smallest of 5, 10, 20, 25, 50, 100 % that holds the
   highest column showing (n columns); for a temperature, from 20 C to 40,
   60, 80 or 100 C */
static void fit_scale(int n)
{
#ifdef METER_TEMP
    static const UWORD steps[] = { 200, 400, 600, T_SPAN };
#else
    static const UBYTE steps[] = { 5, 10, 20, 25, 50, 100 };
#endif
    int i, top = 0;
    if (n > HIST) n = HIST;
    for (i = 0; i < n; i++) {
        int v = hist[(hpos - n + i + HIST * 4) % HIST];
        if (v > top) top = v;
    }
    for (i = 0; i < (int)(sizeof(steps) / sizeof(steps[0])) - 1 && steps[i] < top; i++) ;
    scale = steps[i];
}

/* everything is drawn through a clip region of the window's inside, so
   nothing can reach the borders whatever the size */
static struct Region *clip;
static WORD clip_w, clip_h;

static void set_clip(struct Window *w)
{
    struct Rectangle rc;
    struct Region *old;
    if (clip && clip_w == w->Width && clip_h == w->Height) return;
    old = InstallClipRegion(w->WLayer, NULL);
    if (old) DisposeRegion(old);
    clip = NewRegion();
    if (!clip) return;
    rc.MinX = w->BorderLeft; rc.MinY = w->BorderTop;
    rc.MaxX = w->Width - w->BorderRight - 1; rc.MaxY = w->Height - w->BorderBottom - 1;
    OrRectRegion(clip, &rc);
    InstallClipRegion(w->WLayer, clip);
    clip_w = w->Width;
    clip_h = w->Height;
}

static void draw(struct Window *w, UWORD *pens, int pct, const char *text)
{
    struct RastPort *rp = w->RPort;
    int x0 = w->BorderLeft + 4, y0 = w->BorderTop + 3;
    int x1 = w->Width - w->BorderRight - 5, y1 = w->Height - w->BorderBottom - 4;
    int fh = rp->TxHeight, ty0 = y0, gy0 = y0 + fh + 4, gy1 = y1 - fh - 4, i;
    ULONG bg = ground >= 0 && have_ramp ? (ULONG)ground : pens[BACKGROUNDPEN];
    char num[16];

    if (x1 <= x0 + 8 || y1 <= y0 + 8) return;
    /* nothing is cleared before it is drawn again (that blinked): the
       text rows are filled behind their words, the graph is drawn over */
    SetAPen(rp, pens[BACKGROUNDPEN]);
    if (full_redraw) {                  /* a new size: all of the inside, once */
        RectFill(rp, w->BorderLeft, w->BorderTop, w->Width - w->BorderRight - 1, w->Height - w->BorderBottom - 1);
        full_redraw = 0;
    }
    /* the top line: who, at the left; the figure in the middle. Words are
       drawn with their background (JAM2) and only the gaps filled */
#ifdef METER_TEMP
    if (pct < 0) strcpy(num, "--"); else sprintf(num, "%d.%d\260C", pct / 10, pct % 10);
#else
    if (pct < 0) strcpy(num, "busy"); else sprintf(num, "%d%%", pct);    /* busy: another program, no figure to be had */
#endif
    fit_scale(x1 - x0 - 1);
    {
        int nx = x0 + (x1 - x0 - TextLength(rp, (STRPTR)num, strlen(num))) / 2, lx = x0;
        int ne = nx + TextLength(rp, (STRPTR)num, strlen(num));
        SetDrMd(rp, JAM2);
        SetAPen(rp, pens[TEXTPEN]);
        SetBPen(rp, pens[BACKGROUNDPEN]);
        if (label[0]) {
            int len = strlen(label);
            while (len > 0 && x0 + TextLength(rp, (STRPTR)label, len) > nx - 4) len--;
            Move(rp, x0, ty0 + rp->TxBaseline);
            Text(rp, (STRPTR)label, len);
            lx = rp->cp_x;
        }
        Move(rp, nx, ty0 + rp->TxBaseline);
        Text(rp, (STRPTR)num, strlen(num));
        SetAPen(rp, pens[BACKGROUNDPEN]);
        if (nx > lx) RectFill(rp, lx, ty0, nx - 1, ty0 + rp->TxHeight - 1);
        {   /* the graph's scale, at the right, when it isn't the whole 100 % */
            char sc[16];
            int sw, sx;
#ifdef METER_TEMP
            sprintf(sc, "%d-%d\260C", T_BASE / 10, (T_BASE + scale) / 10);
#else
            if (scale < 100) sprintf(sc, "scale %d%%", scale); else sc[0] = 0;
#endif
            sw = sc[0] ? TextLength(rp, (STRPTR)sc, strlen(sc)) : 0;
            sx = x1 + 1 - sw;
            if (!sc[0] || sx < ne + 8) sx = x1 + 1;
            else {
                SetAPen(rp, pens[TEXTPEN]);
                Move(rp, sx, ty0 + rp->TxBaseline);
                Text(rp, (STRPTR)sc, strlen(sc));
                SetAPen(rp, pens[BACKGROUNDPEN]);
            }
            if (sx > ne) RectFill(rp, ne, ty0, sx - 1, ty0 + rp->TxHeight - 1);
        }
        RectFill(rp, x0, ty0 + rp->TxHeight, x1, gy0 - 1);
        SetDrMd(rp, JAM1);
    }

    /* the last minutes: one column a second, green when low to red when busy */
    if (gy1 > gy0 + 6) {
        int gh = gy1 - gy0 - 1, n = x1 - x0 - 1, q;
        bevel(rp, pens, x0, gy0, x1, gy1, 1);
        if (!rtg || !graph_rtg(rp, x0 + 1, gy0 + 1, x1 - x0 - 1, gy1 - gy0 - 1)) {
            if (n > HIST) n = HIST;
            /* above each column, the ground (and the 25/50/75 % lines) */
            SetAPen(rp, bg);
            for (i = 0; i < x1 - x0 - 1; i++) {
                int x = x0 + 1 + i, c = i - (x1 - x0 - 1 - n), top = 0;
                if (c >= 0) top = col_h(hist[(hpos - n + c + HIST * 4) % HIST], gh) + (hist[(hpos - n + c + HIST * 4) % HIST] ? 1 : 0);
                if (gy1 - 1 - top >= gy0 + 1) { Move(rp, x, gy0 + 1); Draw(rp, x, gy1 - 1 - top); }
            }
            if (grid >= 0 && have_ramp) {
                SetAPen(rp, grid);
                for (q = 1; q < 4; q++) {
                    int y = gy1 - 1 - (gh - 1) * q / 4;
                    for (i = 0; i < x1 - x0 - 1; i++) {
                        int c = i - (x1 - x0 - 1 - n), top = 0;
                        if (c >= 0) top = col_h(hist[(hpos - n + c + HIST * 4) % HIST], gh);
                        if (gy1 - 1 - y > top || (c >= 0 && !hist[(hpos - n + c + HIST * 4) % HIST]) || c < 0)
                            WritePixel(rp, x0 + 1 + i, y);
                    }
                }
            }
            /* band by band, so each pen is set once */
            for (q = 0; q < NRAMP; q++) {
                int lo = (gh - 1) * q / NRAMP, hi = (gh - 1) * (q + 1) / NRAMP;
                ramp_pen(rp, pens, (heat(q, NRAMP) * (NRAMP - 1) + 2048) / 4096, NRAMP);
                for (i = 0; i < n; i++) {
                    int k = (hpos - n + i + HIST * 4) % HIST, v = hist[k], top, x = x1 - n + i;
                    if (!v) continue;
                    top = col_h(v, gh);
                    if (lo >= top) continue;
                    Move(rp, x, gy1 - 1 - lo); Draw(rp, x, gy1 - 1 - (hi > top ? top : hi));
                }
            }
        }
    }

    /* the words, at the bottom (with their background, the rest filled) */
    {
        int len = strlen(text), ty = y1 - rp->TxHeight + 1;
        while (len > 0 && TextLength(rp, (STRPTR)text, len) > x1 - x0) len--;
        SetAPen(rp, pens[BACKGROUNDPEN]);
        if (ty - 1 > gy1) RectFill(rp, x0, gy1 + 1, x1, ty - 1);
        SetDrMd(rp, JAM2);
        SetAPen(rp, pens[TEXTPEN]);
        SetBPen(rp, pens[BACKGROUNDPEN]);
        Move(rp, x0, ty + rp->TxBaseline);
        Text(rp, (STRPTR)text, len);
        SetDrMd(rp, JAM1);
        SetAPen(rp, pens[BACKGROUNDPEN]);
        if (rp->cp_x <= x1) RectFill(rp, rp->cp_x, ty, x1, ty + rp->TxHeight - 1);
    }
}

/* the window's place and size: "x y w h", saved by Snapshot window (here
   or in AmiWave's Settings menu) */
static void snapshot(struct Window *w)
{
    char v[48];
    sprintf(v, "%d %d %d %d", w->LeftEdge, w->TopEdge, w->Width, w->Height);
    SetVar((STRPTR)SNAPVAR, (STRPTR)v, strlen(v), GVF_GLOBAL_ONLY | GVF_SAVE_VAR);
}

static struct NewMenu menus[] = {
    { NM_TITLE, (STRPTR)TITLE,              0, 0, 0, 0 },
    {  NM_ITEM, (STRPTR)"Snapshot window",  (STRPTR)"S", 0, 0, (APTR)1 },
    {  NM_ITEM, NM_BARLABEL,                0, 0, 0, 0 },
    {  NM_ITEM, (STRPTR)"Quit",             (STRPTR)"Q", 0, 0, (APTR)2 },
    {   NM_END, 0, 0, 0, 0, 0 }
};

int main(void)
{
    struct Menu *strip = NULL;
    APTR vi = NULL;
    LONG sx = -1, sy = -1, sw = 0, sh = 0;
    struct Screen *scr;
    struct DrawInfo *dri;
    struct Window *w;
    int quit = 0, tick = 0, last_pct = 0;
    char text[64] = "";

#ifdef METER_ARM
    AARBase = OpenLibrary((STRPTR)AAR_LIB_NAME, AAR_LIB_VERSION);
    if (AARBase) ext = (aar_client_ext_zz9000 *)AARExt(AAR_PLATFORM_ZZ9000, AAR_EXT_ZZ9000_CLIENT);
#endif
    scr = LockPubScreen(NULL);
    if (!scr) return 20;
    dri = GetScreenDrawInfo(scr);
    get_pens(scr);
#ifdef METER_DSP
    mpeg_meter_start();
#endif
#ifdef METER_TEMP
    z3660_find();
#endif
    check_rtg(scr);
    {   /* where it was snapshotted, if it was (and still fits the screen) */
        char v[48];
        if (GetVar((STRPTR)SNAPVAR, (STRPTR)v, sizeof(v), GVF_GLOBAL_ONLY) > 0 &&
            sscanf(v, "%ld %ld %ld %ld", &sx, &sy, &sw, &sh) == 4 &&
            (sx < 0 || sy < 0 || sw < 80 || sh < 40 || sx + sw > scr->Width || sy + sh > scr->Height))
            sx = -1;
    }
    w = OpenWindowTags(NULL,
        WA_Title, (ULONG)TITLE,
        WA_PubScreen, (ULONG)scr,
        sx >= 0 ? WA_Left : TAG_IGNORE, sx,
        sx >= 0 ? WA_Top : TAG_IGNORE, sy,
        sx >= 0 ? WA_Width : WA_InnerWidth, sx >= 0 ? sw : 300,
        sx >= 0 ? WA_Height : WA_InnerHeight, sx >= 0 ? sh : scr->RastPort.TxHeight * 2 + 64,
        WA_MinWidth, 160,
        WA_MinHeight, scr->RastPort.TxHeight * 3 + 40,
        WA_MaxWidth, -1, WA_MaxHeight, -1,
        WA_DragBar, TRUE, WA_DepthGadget, TRUE, WA_CloseGadget, TRUE,
        WA_SizeGadget, TRUE, WA_SizeBBottom, TRUE,
        WA_SimpleRefresh, TRUE,
        WA_IDCMP, IDCMP_CLOSEWINDOW | IDCMP_NEWSIZE | IDCMP_REFRESHWINDOW | IDCMP_MENUPICK,
        TAG_DONE);
    if (w && (vi = GetVisualInfo(scr, TAG_DONE)) != NULL &&
        (strip = CreateMenus(menus, TAG_DONE)) != NULL && LayoutMenus(strip, vi, GTMN_NewLookMenus, TRUE, TAG_DONE))
        SetMenuStrip(w, strip);
    else if (strip) { FreeMenus(strip); strip = NULL; }
    UnlockPubScreen(NULL, scr);
    if (!w || !dri) {
        if (w) CloseWindow(w);
        if (dri) FreeScreenDrawInfo(scr, dri);
        return 20;
    }
    SetFont(w->RPort, dri->dri_Font);
    /* small enough to tuck away, but always room for the two lines and a graph */
    WindowLimits(w, 120, w->BorderTop + w->BorderBottom + w->RPort->TxHeight * 2 + 30, -1, -1);

    while (!quit) {
        struct IntuiMessage *im;
        int redraw = 0, pct = -2;
        while ((im = (struct IntuiMessage *)GetMsg(w->UserPort)) != NULL) {
            if (im->Class == IDCMP_CLOSEWINDOW) quit = 1;
            if (im->Class == IDCMP_MENUPICK) {
                UWORD code = im->Code;
                while (code != MENUNULL) {
                    struct MenuItem *it = ItemAddress(strip, code);
                    if (!it) break;
                    if (GTMENUITEM_USERDATA(it) == (APTR)1) snapshot(w);
                    if (GTMENUITEM_USERDATA(it) == (APTR)2) quit = 1;
                    code = it->NextSelect;
                }
            }
            if (im->Class == IDCMP_NEWSIZE) { redraw = 1; full_redraw = 1; }
            if (im->Class == IDCMP_REFRESHWINDOW) { BeginRefresh(w); EndRefresh(w, TRUE); redraw = 1; full_redraw = 1; }
            ReplyMsg((struct Message *)im);
        }
        if (SetSignal(0, 0) & SIGBREAKF_CTRL_C) quit = 1;
        if (quit) break;
        if (tick++ % 4 == 0) {          /* once a second */
            {
                int was = source;
                pct = measure(text);
                if (source != was) {        /* something else on the DSP: a new graph */
                    memset(hist, 0, sizeof(hist));
                    hpos = 0;
                }
            }
            last_pct = pct;
#ifdef METER_TEMP
            hist[hpos] = (UWORD)t_column(pct);
#else
            hist[hpos] = pct < 0 ? 0 : (UBYTE)pct;     /* no figure: no column (not a false 100 %) */
#endif
            hpos = (hpos + 1) % HIST;
            redraw = 1;
        }
        if (redraw) {
            BOOL fresh = full_redraw;
            set_clip(w);
            draw(w, dri->dri_Pens, last_pct, text);
            if (fresh) RefreshWindowFrame(w);
        }
        Delay(12);
    }
    if (clip) { InstallClipRegion(w->WLayer, NULL); DisposeRegion(clip); }
    if (strip) { ClearMenuStrip(w); FreeMenus(strip); }
    if (vi) FreeVisualInfo(vi);
    CloseWindow(w);
    free_pens();
#ifdef METER_DSP
    mpeg_meter_stop();
#endif
    if (pix) FreeVec(pix);
#ifdef __amigaos4__
    if (ICyberGfx) DropInterface((struct Interface *)ICyberGfx);
#endif
    if (CyberGfxBase) CloseLibrary(CyberGfxBase);
    FreeScreenDrawInfo(scr, dri);
#ifdef METER_ARM
    if (AARBase) CloseLibrary(AARBase);
#endif
    (void)version;
    return 0;
}
