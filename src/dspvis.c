/*
 * AmiWave - spectrum analyser on the AA3000+'s DSP3210
 *
 * Uses Thomas Winischhofer's dsp3210.device and dsp3210.library to load
 * PROGDIR:AmiWave.dsp (built from tools/gendspvis.py) into Chip RAM and
 * start it. The DSP copies its working code into its on-chip RAM and,
 * whenever we trigger DSP interrupt 1, fetches 256 samples, runs a
 * windowed floating-point FFT and returns the power of every band.
 *
 * Everything shared with the DSP is in Chip RAM, as Compatibility Mode
 * (DSPCOMPAT) asks for on accelerator boards. We never wait for the DSP:
 * the answer for frame n is picked up at frame n+1.
 */
#include "platform.h"
#include <exec/types.h>
#include <proto/exec.h>
#include "shared.h"
#include "dspvis.h"

#ifndef AW_NO_DSP

#include <exec/types.h>
#include <exec/memory.h>
#include <exec/io.h>
#include <exec/execbase.h>
#include <exec/lists.h>
#include <dos/dos.h>
#include <proto/exec.h>
#include <proto/dos.h>
#include <clib/alib_protos.h>

#include <string.h>

#include "dspvis.h"
#include "shared.h"

#define MODULE_FILE   "PROGDIR:AmiWave.dsp"
#define MAXBANDS      64
#define NSAMPLES      256
#define DSP_DATA      0x5003F800UL     /* FFT buffer in on-chip RAM (gendspvis.py) */

#define ST_BOOTED 1
#define ST_BUSY   2
#define ST_DONE   3
#define ST_DEAD   0x80000000UL

/* devices/dsp3210.h */
#define DSP_INIT          (CMD_NONSTD)
#define DSP_HALT          (CMD_NONSTD + 1)
#define DSP_START         (CMD_NONSTD + 2)
#define DSP_TRIGGERINT1   (CMD_NONSTD + 15)
#define DSP_SETSTARTADDR  (CMD_NONSTD + 26)
#define DSPF_EXCLUSIVE    1

/* libraries/dsp3210.h */
struct GlobSymHeader {
    ULONG  d32_GSID;
    APTR   d32_UserSymbols;
    struct MinList d32_Symbols;
};
#define DSP3210_GSYMTABLEID 0x00fc2011

/* shared with the DSP (data_input / data_output in gendspvis.py) */
struct VisIn {
    ULONG seq;
    ULONG nbands;
    ULONG edges[MAXBANDS * 2];   /* DSP address of first bin, bins - 1 */
    LONG  samples[NSAMPLES];
};
struct VisOut {
    ULONG status;
    ULONG seq;
    ULONG bands[MAXBANDS];       /* IEEE float band powers */
};

static struct MsgPort *port;
static struct IOStdReq *req;
static BOOL dev_open;
static struct Library *DSP3210Base;
static APTR module;
static struct GlobSymHeader symtab;
static volatile struct VisIn *vin;
static volatile struct VisOut *vout;
static ULONG seq;
static BOOL pending;
static int busy_frames;
static BOOL running;

/* ---- dsp3210.library calls ---------------------------------------- */

static APTR DSPLoadModChip(const char *name, struct GlobSymHeader *gs, APTR unit)
{
    register APTR d0 __asm("d0");
    register const char *a0 __asm("a0") = name;
    register struct GlobSymHeader *a1 __asm("a1") = gs;
    register APTR a2 __asm("a2") = unit;
    register struct Library *a6 __asm("a6") = DSP3210Base;
    __asm volatile ("jsr a6@(-78:W)"
                    : "=r"(d0), "+r"(a0), "+r"(a1)
                    : "r"(a2), "r"(a6)
                    : "d1", "cc", "memory");
    return d0;
}

static void DSPUnloadMod(APTR mod, APTR unit)
{
    register APTR a0 __asm("a0") = mod;
    register APTR a1 __asm("a1") = unit;
    register struct Library *a6 __asm("a6") = DSP3210Base;
    __asm volatile ("jsr a6@(-54:W)"
                    : "+r"(a0), "+r"(a1)
                    : "r"(a6)
                    : "d0", "d1", "cc", "memory");
}

static ULONG DSPFindSymbol(struct GlobSymHeader *gs, const char *name)
{
    register ULONG d0 __asm("d0");
    register struct GlobSymHeader *a0 __asm("a0") = gs;
    register const char *a1 __asm("a1") = name;
    register struct Library *a6 __asm("a6") = DSP3210Base;
    __asm volatile ("jsr a6@(-60:W)"
                    : "=r"(d0), "+r"(a0), "+r"(a1)
                    : "r"(a6)
                    : "d1", "cc", "memory");
    return d0;
}

static void DSPFreeAllSymbolTables(struct GlobSymHeader *gs)
{
    register struct GlobSymHeader *a0 __asm("a0") = gs;
    register struct Library *a6 __asm("a6") = DSP3210Base;
    __asm volatile ("jsr a6@(-90:W)"
                    : "+r"(a0)
                    : "r"(a6)
                    : "d0", "d1", "a1", "cc", "memory");
}

/* ------------------------------------------------------------------- */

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

static ULONG read_status(void)
{
    CacheClearE((APTR)vout, sizeof(struct VisOut), CACRF_ClearD);
    return vout->status;
}

BOOL dspvis_active(void)
{
    return running;
}

ULONG dspvis_done_frames;

/* how long the DSP takes for one frame: hand it one and watch (once) */
ULONG dspvis_measure(const short *samples, const int *edges, int nbands, ULONG (*clock)(void), ULONG clock_hz)
{
    long lg8[MAXBANDS];
    ULONG t0, t;
    int k;
    if (!running || !clock || !clock_hz) return 0;
    for (k = 0; k < 60 && pending; k++) { dspvis_frame(samples, edges, nbands, lg8); Delay(1); }
    if (pending) return 0;
    dspvis_frame(samples, edges, nbands, lg8);       /* starts one */
    t0 = clock();
    for (;;) {
        ULONG st = read_status();
        t = clock() - t0;
        if ((st == ST_DONE && vout->seq == seq) || st == ST_DEAD) break;
        if (t > clock_hz / 20) return 0;            /* 50 ms: something is wrong */
    }
    return (ULONG)((unsigned long long)t * 1000000UL / clock_hz);
}

/* is the DSP free? 1 free, 0 someone has it, -1 no dsp3210.device */
int dsp_probe(void)
{
    struct MsgPort *mp = CreateMsgPort();
    struct IOStdReq *r = mp ? (struct IOStdReq *)CreateIORequest(mp, sizeof(struct IOStdReq)) : NULL;
    int res = -1;
    BPTR l;
    if (r) {
        if (OpenDevice((STRPTR)"dsp3210.device", 0xffff, (struct IORequest *)r, DSPF_EXCLUSIVE) == 0) {
            CloseDevice((struct IORequest *)r);
            res = 1;
        } else {
            l = Lock((STRPTR)"DEVS:dsp3210.device", ACCESS_READ);
            if (l) { UnLock(l); res = 0; }
        }
        DeleteIORequest((struct IORequest *)r);
    }
    if (mp) DeleteMsgPort(mp);
    return res;
}

void dspvis_close(void)
{
    if (dev_open) {
        if (running) dev_cmd(DSP_HALT, NULL);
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
    dev_open = FALSE;
    DSP3210Base = NULL;
    module = NULL;
    running = FALSE;
    vin = NULL;
    vout = NULL;
}

BOOL dspvis_open(char *err)
{
    ULONG entry, in, out;
    BPTR lock;
    int i;

    if (running) return TRUE;

    /* quietly skip machines without the drivers or the module */
    lock = Lock((STRPTR)MODULE_FILE, ACCESS_READ);
    if (!lock) {
        aw_strlcpy(err, "AmiWave.dsp is missing", 128);
        return FALSE;
    }
    UnLock(lock);

    port = CreateMsgPort();
    if (port) req = (struct IOStdReq *)CreateIORequest(port, sizeof(struct IOStdReq));
    if (!req) {
        aw_strlcpy(err, "Out of memory", 128);
        dspvis_close();
        return FALSE;
    }
    if (OpenDevice((STRPTR)"dsp3210.device", 0xffff, (struct IORequest *)req, DSPF_EXCLUSIVE) != 0) {
        aw_strlcpy(err, "No DSP3210 (dsp3210.device)", 128);
        dspvis_close();
        return FALSE;
    }
    dev_open = TRUE;

    DSP3210Base = OpenLibrary((STRPTR)"dsp3210.library", 7);
    if (!DSP3210Base) {
        aw_strlcpy(err, "dsp3210.library 7+ is missing", 128);
        dspvis_close();
        return FALSE;
    }

    if (dev_cmd(DSP_INIT, NULL) != 0) {
        aw_strlcpy(err, "DSP_INIT failed", 128);
        dspvis_close();
        return FALSE;
    }

    memset(&symtab, 0, sizeof(symtab));
    symtab.d32_GSID = DSP3210_GSYMTABLEID;
    NewList((struct List *)&symtab.d32_Symbols);

    module = DSPLoadModChip(MODULE_FILE, &symtab, req->io_Unit);
    if ((ULONG)module & 1) {
        module = NULL;
        aw_strlcpy(err, "Can't load AmiWave.dsp", 128);
        dspvis_close();
        return FALSE;
    }

    /* on the AA3000+ the DSP sees memory at the CPU's addresses */
    entry = DSPFindSymbol(&symtab, "vismain");
    in = DSPFindSymbol(&symtab, "data_input");
    out = DSPFindSymbol(&symtab, "data_output");
    if (!entry || !in || !out) {
        aw_strlcpy(err, "AmiWave.dsp is damaged", 128);
        dspvis_close();
        return FALSE;
    }
    vin = (struct VisIn *)in;
    vout = (struct VisOut *)out;
    vout->status = 0;
    vout->seq = 0;
    CacheClearE((APTR)vout, sizeof(struct VisOut), CACRF_ClearD);

    if (dev_cmd(DSP_SETSTARTADDR, (APTR)entry) != 0 || dev_cmd(DSP_START, NULL) != 0) {
        aw_strlcpy(err, "DSP did not start", 128);
        dspvis_close();
        return FALSE;
    }
    running = TRUE;

    for (i = 0; i < 50 && read_status() != ST_BOOTED; i++) Delay(1);
    if (vout->status != ST_BOOTED) {
        aw_strlcpy(err, "DSP did not answer", 128);
        dspvis_close();
        return FALSE;
    }
    seq = 0;
    pending = FALSE;
    busy_frames = 0;
    return TRUE;
}

/* IEEE float power -> log2(magnitude) * 8 on vis.c's scale. The DSP's
   unscaled FFT of 16-bit samples is 2^10 larger than vis.c's. */
static long power_to_lg8(ULONG bits)
{
    long e, lg;
    if ((LONG)bits <= 0) return 0;
    e = (long)((bits >> 23) & 0xff) - 127;
    lg = e * 8 + (long)((bits >> 20) & 7);      /* log2(power) * 8 */
    lg = lg / 2 - 80;                           /* log2(magnitude) * 8 */
    return lg < 0 ? 0 : lg;
}

int dspvis_frame(const short *samples, const int *edges, int nbands, long *lg8)
{
    int i, got = 0;
    ULONG st;

    if (!running) return -1;
    if (nbands > MAXBANDS) nbands = MAXBANDS;

    if (pending) {
        st = read_status();
        if (st == ST_DONE && vout->seq == seq) {
            for (i = 0; i < nbands; i++) lg8[i] = power_to_lg8(vout->bands[i]);
            dspvis_done_frames++;
            pending = FALSE;
            busy_frames = 0;
            got = 1;
        } else if (st == ST_DEAD || ++busy_frames > 50) {
            dspvis_close();
            return -1;
        } else
            return 0;           /* still working on the last one */
    }

    /* next frame */
    seq++;
    vin->seq = seq;
    vin->nbands = nbands;
    for (i = 0; i < nbands; i++) {
        int first = edges[i], last = edges[i + 1];
        if (last <= first) last = first + 1;
        vin->edges[i * 2] = DSP_DATA + (ULONG)first * 8;
        vin->edges[i * 2 + 1] = (ULONG)(last - first - 1);
    }
    for (i = 0; i < NSAMPLES; i++) vin->samples[i] = samples[i];
    CacheClearE((APTR)vin, sizeof(struct VisIn), CACRF_ClearD);
    if (dev_cmd(DSP_TRIGGERINT1, NULL) != 0) {
        dspvis_close();
        return -1;
    }
    pending = TRUE;
    return got;
}

#else  /* AW_NO_DSP */

BOOL dspvis_open(char *err)
{
    aw_strlcpy(err, "no DSP3210 support in this build", 128);
    return FALSE;
}
void dspvis_close(void) {}
BOOL dspvis_active(void) { return FALSE; }
int dsp_probe(void) { return -1; }
ULONG dspvis_done_frames;
ULONG dspvis_measure(const short *s, const int *e, int n, ULONG (*c)(void), ULONG hz) { (void)s; (void)e; (void)n; (void)c; (void)hz; return 0; }
int dspvis_frame(const short *samples, const int *edges, int nbands, long *lg8)
{
    (void)samples; (void)edges; (void)nbands; (void)lg8;
    return 0;
}
#endif
