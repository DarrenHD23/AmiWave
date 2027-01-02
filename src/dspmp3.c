/*
 * AmiWave - MP3 synthesis on the AA3000+'s DSP3210
 *
 * Loads PROGDIR:AmiWaveMP3.dsp (built from tools/gendspmp3.py) with
 * Thomas Winischhofer's dsp3210.library and starts it. Jobs are described
 * in the module's job block (Chip RAM); the subband samples, the pcm and
 * the filter histories live in RAM the DSP can reach directly.
 */
#include "platform.h"
#include <exec/types.h>
#include <proto/exec.h>
#include "shared.h"
#include "dspmp3.h"
#include <stdio.h>
#include <string.h>

#ifndef AW_NO_DSP

#include <exec/memory.h>
#include <exec/io.h>
#include <exec/lists.h>
#include <dos/dos.h>
#include <proto/exec.h>
#include <proto/dos.h>
#include <clib/alib_protos.h>
#include <string.h>
#include <stdio.h>

#define MODULE_FULL "PROGDIR:AmiWaveMP3.dsp"
#define MODULE_HALF "PROGDIR:AmiWaveMP3h.dsp"
#define ST_DEAD     0x80000000UL
#define PCM_BYTES   (2 * 36 * 32 * 2)
#define HIST_BYTES  (2 * 544 * 4)
#define SB_BYTES    (2 * 36 * 32 * 4)
#define XR_BYTES    (64 + 2 * 2 * 576 * 4)
#define OV_BYTES    (2 * 32 * 18 * 4)

#define DSP_INIT          (CMD_NONSTD)
#define DSP_HALT          (CMD_NONSTD + 1)
#define DSP_START         (CMD_NONSTD + 2)
#define DSP_TRIGGERINT1   (CMD_NONSTD + 15)
#define DSP_SETSTARTADDR  (CMD_NONSTD + 26)
#define DSP_READZERO      (CMD_NONSTD + 27)
#define DSPF_EXCLUSIVE    1
#define DSP3210_GSYMTABLEID 0x00fc2011

struct GlobSymHeader { ULONG d32_GSID; APTR d32_UserSymbols; struct MinList d32_Symbols; };

/* the module's job block (gendspmp3.py) */
struct JobDesc { ULONG nch, nslots, in, out, n1, out2, pad[2]; };
struct JobBlock {
    ULONG queued, done, hist;
    struct JobDesc job[DSPMP3_QUEUE];
};

static struct Library *DSP3210Base;
static struct MsgPort *port;
static struct IOStdReq *req;
static BOOL dev_open, running;
/* the request as OpenDevice left it: checked before every command, since
   AmigaOS 3.2 stops with "IO after close" (0100000C) when it is not */
static struct Device *req_dev;
static struct Unit *req_unit;
ULONG dspmp3_req_damage;                /* times it wasn't (see dspmp3.h) */
ULONG dspmp3_req_bad_dev, dspmp3_req_bad_unit;
static APTR module;
static struct GlobSymHeader symtab;
static volatile struct JobBlock *jb;
static volatile ULONG *status;
static float *hist;
static WORD *pcm[DSPMP3_QUEUE];
static ULONG *xrb[DSPMP3_XRBUFS];
static float *ovl;
static BYTE xr_env = -2, xr_off, half, abandon;
static BYTE xr_slow_at[2];              /* too slow for the IMDCT as well: at the full rate, at half of it */
#define xr_slow (xr_slow_at[half ? 1 : 0])
static const char *module_file = MODULE_FULL;
static ULONG queued, collected;
static UBYTE boot_tries;               /* starts it took (1 is normal) */
static UBYTE job_nslots[DSPMP3_QUEUE], job_direct[DSPMP3_QUEUE];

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
    if (req->io_Device != req_dev || req->io_Unit != req_unit) {
        /* something wrote over it (or closed it): put it back rather than
           hand exec a dead request, and count it */
        if (!dspmp3_req_damage) {
            dspmp3_req_bad_dev = (ULONG)req->io_Device;
            dspmp3_req_bad_unit = (ULONG)req->io_Unit;
        }
        dspmp3_req_damage++;
        req->io_Device = req_dev;
        req->io_Unit = req_unit;
    }
    req->io_Command = cmd; req->io_Flags = IOF_QUICK; req->io_Data = data;
    req->io_Offset = 0; req->io_Length = 0;
    aw_player_where = "dsp3210.device: a command";
    DoIO((struct IORequest *)req);
    aw_player_where = NULL;
    return req->io_Error;
}

/* Where the DSP's buffers go: ENV:AmiWave/DSPRAM = "chip" (Chip RAM, the
   compatible choice), "board" (the A3000's own 32-bit RAM on the
   motherboard) or "card" (the accelerator's RAM). Not set, or anything
   else: as DSPCOMPAT says. With it set (Thomas Winischhofer's installer
   does that) Chip RAM, as dsp3210.library does for its own: his STATUS.doc
   has the DSP locking up a CyberStorm MKII in the motherboard's RAM, and
   corrupting SCSI transfers from the accelerator's. Without it, the A3000's
   RAM. DSPTest on an AA3000+ with a Z3660: a word wrong now and then in the
   card's RAM, never in the A3000's or Chip RAM. Board and card fall back to
   Chip RAM when there is none the DSP can reach.
   The 68k never copies to or from these buffers with CopyMemQuick: on a
   68060 that is MOVE16, which the A3000's RAM and Chip RAM can't do
   (player.c dsp_copy).
   Each block starts with { 0, size } so dspmp3_free() can give it back. */
static int use_board = -1;              /* 2 chip, 1 board, 0 card */
static const char *ram_why = "";        /* what chose it, for T:AmiWave.log */
int dspmp3_ram = -1;                    /* see dspmp3.h */

static struct MemHeader *board_mem(void)
{
    struct MemHeader *mh;
    for (mh = (struct MemHeader *)SysBase->MemList.lh_Head; mh->mh_Node.ln_Succ;
         mh = (struct MemHeader *)mh->mh_Node.ln_Succ)
        if ((ULONG)mh->mh_Lower >= 0x07000000UL && (ULONG)mh->mh_Upper <= 0x08000000UL &&
            !(mh->mh_Attributes & MEMF_CHIP)) return mh;
    return NULL;
}

static void choose_ram(void)
{
    if (dspmp3_ram >= 0) { use_board = dspmp3_ram == 1 ? 1 : dspmp3_ram == 2 ? 2 : 0; ram_why = "as asked"; return; }
    if (use_board < 0) {
        char v[16];
        if (GetVar((STRPTR)"AmiWave/DSPRAM", (STRPTR)v, sizeof(v), 0) > 1) {
            char c = v[0] | 0x20, c2 = v[1] | 0x20;
            if (c == 'c' && c2 == 'h') use_board = 2;                   /* chip */
            else if (c == 'c' && c2 == 'a') use_board = 0;              /* card */
            else if (c == 'b') use_board = 1;                           /* board */
        }
        if (use_board >= 0) ram_why = "DSPRAM";
        else if (GetVar((STRPTR)"DSPCOMPAT", (STRPTR)v, sizeof(v), 0) >= 0) {
            /* set at all, whatever to: the same test as dsp3210.library's */
            use_board = 2;
            ram_why = "DSPCOMPAT";
        } else {
            use_board = 1;
            ram_why = "no DSPCOMPAT";
        }
    }
}

BOOL dspmp3_reachable(const void *p, ULONG size)
{
    ULONG a = (ULONG)p, b = a + size;
    choose_ram();
    if (b <= 0x00200000UL) return TRUE;                         /* Chip RAM */
    if (use_board == 2) return FALSE;                           /* Chip RAM only, then */
    if (use_board == 0) return a >= 0x07000000UL && b <= 0x10000000UL;     /* asked for the card's */
    return a >= 0x07000000UL && b <= 0x08000000UL;              /* the A3000's own 32-bit RAM */
}

APTR dspmp3_alloc(ULONG size)
{
    ULONG *p = NULL;
    choose_ram();
    size += 16;                                 /* the header, keeping 16-byte alignment */
    if (use_board == 1) {
        /* a free piece of the A3000's RAM, taken through exec's own AllocAbs
           (not Allocate() on its MemHeader behind exec's back, which memory
           patches that keep their own books don't survive). The free list
           is only looked at, each piece checked to be inside the RAM */
        struct MemHeader *mh;
        Forbid();
        mh = board_mem();
        if (mh) {
            struct MemChunk *mc = mh->mh_First;
            int n = 0;
            ULONG lo = (ULONG)mh->mh_Lower, hi = (ULONG)mh->mh_Upper;
            while (mc && n++ < 4096 && (ULONG)mc >= lo && (ULONG)mc < hi && !((ULONG)mc & 7)) {
                ULONG a = ((ULONG)mc + 15) & ~15UL, end = (ULONG)mc + mc->mc_Bytes;
                if (end <= hi && end > a && end - a >= size) {
                    p = AllocAbs(size, (APTR)a);
                    if (p) break;
                }
                mc = mc->mc_Next;
            }
        }
        Permit();
        if (p) memset(p, 0, size);
    } else if (use_board == 0) {
        p = AllocMem(size, MEMF_FAST | MEMF_CLEAR);
        if (p && !dspmp3_reachable(p, size)) { FreeMem(p, size); p = NULL; }
    }
    if (!p) p = AllocMem(size, MEMF_CHIP | MEMF_CLEAR);        /* slower, but always right */
    if (!p) return NULL;
    p[0] = 0; p[1] = size;
    /* the zeroes out of the 68060's copyback cache now: pushed out later,
       they would land on top of what the DSP has written meanwhile */
    CacheClearE(p, size, CACRF_ClearD);
    return p + 4;
}

void dspmp3_free(APTR mem)
{
    ULONG *p = (ULONG *)mem;
    if (!p) return;
    p -= 4;
    FreeMem(p, p[1]);
}

static ULONG done_count(void)
{
    CacheClearE((APTR)jb, sizeof(*jb), CACRF_ClearD);
    return jb->done;
}

/* the busy meter: the last 50 looks (2 s at 25 a second), so it moves in
   steps of 2 % and not 10 */
#define BUSY_N 50
static UBYTE busy_ring[BUSY_N], busy_pos, busy_fill, busy_on;
static int busy_pct = -1;

int dspmp3_busy(void)
{
    volatile ULONG *st = status;
    UBYTE on;
    if (!running || !st) { busy_pos = busy_fill = busy_on = 0; return busy_pct = -1; }
    CacheClearE((APTR)st, 4, CACRF_ClearD);
    on = *st == 2;
    if (busy_fill == BUSY_N) busy_on -= busy_ring[busy_pos];
    else busy_fill++;
    busy_ring[busy_pos] = on;
    busy_on += on;
    busy_pos = (busy_pos + 1) % BUSY_N;
    if (busy_fill >= 10) busy_pct = busy_on * 100 / busy_fill;
    return busy_pct;
}

BOOL dspmp3_dead(void)
{
    if (!running) return TRUE;
    CacheClearE((APTR)status, 4, CACRF_ClearD);
    return *status == ST_DEAD;
}

void dspmp3_close(void)
{
    int i;
    /* let the DSP finish what it was given before it is halted and its
       buffers are freed: it must never write into memory we gave back */
    if (running && jb) {
        for (i = 0; i < 25 && !abandon && (LONG)(done_count() - queued) < 0 && !dspmp3_dead(); i++) {
            if (i == 5) dev_cmd(DSP_TRIGGERINT1, NULL);     /* a lost wake-up */
            Delay(1);
        }
    }
    if (dev_open) {
        if (running) dev_cmd(DSP_HALT, NULL);
        if (module && DSP3210Base) DSPUnloadMod(module, req->io_Unit);
    }
    if (DSP3210Base) { DSPFreeAllSymbolTables(&symtab); CloseLibrary(DSP3210Base); }
    if (dev_open) CloseDevice((struct IORequest *)req);
    if (req) DeleteIORequest((struct IORequest *)req);
    if (port) DeleteMsgPort(port);
    for (i = 0; i < DSPMP3_QUEUE; i++) { dspmp3_free(pcm[i]); pcm[i] = NULL; }
    for (i = 0; i < DSPMP3_XRBUFS; i++) { dspmp3_free(xrb[i]); xrb[i] = NULL; }
    dspmp3_free(ovl);
    dspmp3_free(hist);
    ovl = NULL;
    hist = NULL; port = NULL; req = NULL; dev_open = running = FALSE;
    DSP3210Base = NULL; module = NULL; jb = NULL; status = NULL;
    abandon = 0;
    use_board = -1;                     /* the player's first dspmp3_alloc() for the next track comes
                                           before dspmp3_open(): it reads the setting anew */
}

int dspmp3_slot_frames(void) { return half ? 16 : 32; }

/* for T:AmiWave.log: where the DSP's buffers ended up */
void dspmp3_describe(char *out, int n)
{
    if (n < 200) { if (n) out[0] = 0; return; }
    sprintf(out, "68k+DSP%s: RAM %s (%s), start %d, IMDCT %s; sound %08lx, history %08lx, xr %08lx, overlap %08lx",
             half ? " half" : "", /* where they are, not what was asked for: Chip RAM is the way out */
             (ULONG)hist < 0x00200000UL ? "chip" : (ULONG)hist < 0x08000000UL ? "A3000" : "card", ram_why, (int)boot_tries,
             (ovl && !xr_slow) ? "on the DSP" : "on the 68k",
             (unsigned long)pcm[0], (unsigned long)hist, (unsigned long)xrb[0], (unsigned long)ovl);
}

/* starts the loaded module, up to three times. ST_BOOTED (1) can be gone
   before we look: an interrupt still pending from before wakes the module at
   once and, with nothing to do, it goes on to ST_DONE (3). So any state but
   0 and ST_DEAD is an answer. After a failure err says how far it got:
   the DSP clears the start address at physical address 0 when it wakes up
   (DSP_READZERO, as dsp3210devtest checks) */
static BOOL boot(ULONG entry, char *err)
{
    ULONG st = 0, zero = 0;
    int i;
    for (boot_tries = 1; boot_tries <= 3; boot_tries++) {
        if (boot_tries > 1) { dev_cmd(DSP_HALT, NULL); Delay(5); }
        *status = 0;
        CacheClearE((APTR)status, 4, CACRF_ClearD);
        if (dev_cmd(DSP_SETSTARTADDR, (APTR)entry) != 0 || dev_cmd(DSP_START, NULL) != 0) {
            aw_strlcpy(err, "DSP did not start", 128);
            return FALSE;
        }
        running = TRUE;
        for (i = 0; i < 50; i++) {
            CacheClearE((APTR)status, 4, CACRF_ClearD);
            st = *status;
            if (st) break;
            Delay(1);
        }
        if (st >= 1 && st <= 3) return TRUE;
        zero = dev_cmd(DSP_READZERO, NULL) == 0 ? req->io_Actual : 0xFFFFFFFFUL;
    }
    sprintf(err, "DSP did not answer: %s (status %08lx, start %08lx, zero %08lx)",
            st == ST_DEAD ? "its program crashed" : st ? "strange status"
            : zero == entry ? "it never woke up" : zero == 0 ? "it woke up, then hung" : "no idea why",
            (unsigned long)st, (unsigned long)entry, (unsigned long)zero);
    return FALSE;
}

BOOL dspmp3_open(char *err, int want_half)
{
    ULONG entry;
    BPTR lock;
    int i;

    if (running) return TRUE;
    half = want_half != 0;
    module_file = half ? MODULE_HALF : MODULE_FULL;
    lock = Lock((STRPTR)module_file, ACCESS_READ);
    if (!lock) { aw_strlcpy(err, half ? "AmiWaveMP3h.dsp is missing" : "AmiWaveMP3.dsp is missing", 128); return FALSE; }
    UnLock(lock);

    use_board = -1;                     /* ENV: read again for every track (the settings window) */
    hist = dspmp3_alloc(HIST_BYTES);
    for (i = 0; i < DSPMP3_QUEUE; i++) pcm[i] = dspmp3_alloc(PCM_BYTES);
    xr_env = -2;
    if (xr_env == -2) {                 /* ENV:AmiWave/DSPIMDCT: on, off, or not set (-1) */
        char v[16];
        xr_env = -1;
        if (GetVar((STRPTR)"AmiWave/DSPIMDCT", (STRPTR)v, sizeof(v), 0) > 0 && (v[0] == 'o' || v[0] == 'O'))
            xr_env = (v[1] == 'n' || v[1] == 'N');
    }
    /* by default only at half the rate: at the full rate the AA3000+'s DSP
       can't keep up with the IMDCT as well */
    xr_off = xr_env < 0 ? !half : !xr_env;
    if (!xr_off && !xr_slow) {
        ovl = dspmp3_alloc(OV_BYTES);
        for (i = 0; ovl && i < DSPMP3_XRBUFS; i++) xrb[i] = dspmp3_alloc(XR_BYTES);
        if (!xrb[DSPMP3_XRBUFS - 1]) {          /* short of memory: the synthesis only */
            for (i = 0; i < DSPMP3_XRBUFS; i++) { dspmp3_free(xrb[i]); xrb[i] = NULL; }
            dspmp3_free(ovl);
            ovl = NULL;
        }
    }
    port = CreateMsgPort();
    if (port) req = (struct IOStdReq *)CreateIORequest(port, sizeof(struct IOStdReq));
    if (!req || !hist || !pcm[DSPMP3_QUEUE - 1]) {
        aw_strlcpy(err, "Out of memory", 128);
        dspmp3_close();
        return FALSE;
    }
    /* the visualiser may still be letting go of the DSP: try for a second */
    for (i = 0; i < 10; i++) {
        if (OpenDevice((STRPTR)"dsp3210.device", 0xffff, (struct IORequest *)req, DSPF_EXCLUSIVE) == 0) break;
        Delay(5);
    }
    if (i == 10) {
        aw_strlcpy(err, "No DSP3210, or it is in use", 128);
        dspmp3_close();
        return FALSE;
    }
    dev_open = TRUE;
    req_dev = req->io_Device;
    req_unit = req->io_Unit;
    DSP3210Base = OpenLibrary((STRPTR)"dsp3210.library", 7);
    if (!DSP3210Base) { aw_strlcpy(err, "dsp3210.library 7+ is missing", 128); dspmp3_close(); return FALSE; }
    if (dev_cmd(DSP_INIT, NULL) != 0) { aw_strlcpy(err, "DSP_INIT failed", 128); dspmp3_close(); return FALSE; }

    memset(&symtab, 0, sizeof(symtab));
    symtab.d32_GSID = DSP3210_GSYMTABLEID;
    NewList((struct List *)&symtab.d32_Symbols);
    module = DSPLoadModChip(module_file, &symtab, req->io_Unit);
    if ((ULONG)module & 1) {
        module = NULL;
        aw_strlcpy(err, "Can't load AmiWaveMP3.dsp", 128);
        dspmp3_close();
        return FALSE;
    }
    entry = DSPFindSymbol(&symtab, "mp3main");
    jb = (struct JobBlock *)DSPFindSymbol(&symtab, "job");
    status = (ULONG *)DSPFindSymbol(&symtab, "status");
    if (!entry || !jb || !status) {
        aw_strlcpy(err, "AmiWaveMP3.dsp is damaged", 128);
        dspmp3_close();
        return FALSE;
    }
    jb->queued = jb->done = 0;
    jb->hist = (ULONG)hist;
    queued = collected = 0;
    CacheClearE(hist, HIST_BYTES, CACRF_ClearD);
    CacheClearE((APTR)jb, sizeof(*jb), CACRF_ClearD);
    if (!boot(entry, err)) { dspmp3_close(); return FALSE; }
    return TRUE;
}

int dspmp3_pending(void)
{
    return (int)(queued - collected);
}

ULONG *dspmp3_xr(int i)
{
    return running && ovl && !xr_slow && i >= 0 && i < DSPMP3_XRBUFS ? xrb[i] : NULL;
}

/* a DSP3210 float (24-bit two's complement mantissa s.f in bits 31-8,
   exponent bias 128 in bits 7-0) to libmad's fixed point (1.0 = 2^28) */
static LONG dsp_to_fixed(ULONG v)
{
    LONG m = (LONG)v >> 8, sh = (LONG)(v & 0xff) - 123;
    if (!v) return 0;
    m += m < 0 ? -0x800000L : 0x800000L;        /* the hidden 1 */
    if (sh >= 0) {
        if (sh > 6) sh = 6;                     /* +-2^30 at most */
        return m << sh;
    }
    return sh <= -31 ? 0 : m >> -sh;
}

void dspmp3_overlap_out(LONG *overlap)
{
    int i;
    if (!ovl || !overlap) return;
    CacheClearE(ovl, OV_BYTES, CACRF_ClearD);
    for (i = 0; i < 2 * 32 * 18; i++) overlap[i] = dsp_to_fixed(((ULONG *)ovl)[i]);
}

void dspmp3_abandon(void)
{
    abandon = 1;            /* dspmp3_close: halt it at once, don't wait for it */
}

void dspmp3_xr_stop(LONG *overlap)
{
    int i;
    xr_slow = 1;
    if (!ovl || !overlap) return;
    CacheClearE(ovl, OV_BYTES, CACRF_ClearD);
    for (i = 0; i < 2 * 32 * 18; i++) overlap[i] = dsp_to_fixed(((ULONG *)ovl)[i]);
}

BOOL dspmp3_submit(const void *sbsample, int nch, int nslots, WORD *direct, int ndirect,
                   const void *xr)
{
    int k = queued & (DSPMP3_QUEUE - 1);
    if (!running || queued - collected >= DSPMP3_QUEUE) return FALSE;
    CacheClearE((APTR)sbsample, SB_BYTES, CACRF_ClearD);
    jb->job[k].nch = nch;
    jb->job[k].nslots = nslots;
    jb->job[k].in = (ULONG)sbsample;
    if (xr && ovl) {
        CacheClearE((APTR)xr, XR_BYTES, CACRF_ClearD);
        jb->job[k].pad[0] = (ULONG)xr;
        jb->job[k].pad[1] = (ULONG)ovl;
    } else
        jb->job[k].pad[0] = jb->job[k].pad[1] = 0;
    if (!direct || ndirect <= 0) { direct = NULL; ndirect = 0; }
    if (ndirect > nslots) ndirect = nslots;
    jb->job[k].out = direct ? (ULONG)direct : (ULONG)pcm[k];
    jb->job[k].n1 = direct ? ndirect : nslots;
    jb->job[k].out2 = (ULONG)pcm[k];
    job_nslots[k] = nslots;
    job_direct[k] = ndirect;
    jb->queued = ++queued;
    CacheClearE((APTR)jb, sizeof(*jb), CACRF_ClearD);
    dev_cmd(DSP_TRIGGERINT1, NULL);
    return TRUE;
}

const WORD *dspmp3_result(int wait, int *nslots, int *ndirect)
{
    int k = collected & (DSPMP3_QUEUE - 1), tries = 0;
    ULONG before;
    if (!running || queued == collected) return NULL;
    /* one look at the DSP's progress (each look flushes the data cache,
       which some 68060.library versions do for the whole cache) */
    before = done_count();
    while ((LONG)(before - collected) <= 0) {
        ULONG now;
        if (!wait) return NULL;
        Delay(1);
        now = done_count();
        /* a wake-up that came just as the DSP went to sleep is lost: ask again */
        if (now == before) {
            if (dspmp3_dead()) return NULL;
            dev_cmd(DSP_TRIGGERINT1, NULL);
        }
        before = now;
        if (++tries > 25) return NULL;          /* half a second (a job takes ~26 ms): the DSP is stuck */
    }
    *nslots = job_nslots[k];
    *ndirect = job_direct[k];
    if (job_nslots[k] > job_direct[k])
        CacheClearE(pcm[k], (ULONG)(job_nslots[k] - job_direct[k]) * dspmp3_slot_frames() * 4, CACRF_ClearD);
    return pcm[k];
}

void dspmp3_release(void)
{
    if (queued != collected) collected++;
}

void dspmp3_reset(void)
{
    int n, s;
    while (queued != collected) {
        if (!dspmp3_result(1, &n, &s)) break;
        dspmp3_release();
    }
    queued = collected = done_count();
    if (hist) {
        memset(hist, 0, HIST_BYTES);
        CacheClearE(hist, HIST_BYTES, CACRF_ClearD);
    }
    if (ovl) {
        memset(ovl, 0, OV_BYTES);
        CacheClearE(ovl, OV_BYTES, CACRF_ClearD);
    }
}

#else  /* AW_NO_DSP */

int dspmp3_slot_frames(void) { return 32; }
BOOL dspmp3_open(char *err, int half) { (void)half; aw_strlcpy(err, "no DSP3210 support in this build", 128); return FALSE; }
void dspmp3_close(void) {}
APTR dspmp3_alloc(ULONG size) { (void)size; return NULL; }
void dspmp3_free(APTR mem) { (void)mem; }
BOOL dspmp3_reachable(const void *p, ULONG size) { (void)p; (void)size; return FALSE; }
int dspmp3_pending(void) { return 0; }
BOOL dspmp3_submit(const void *sb, int nch, int nslots, WORD *direct, int ndirect, const void *xr) { (void)sb; (void)nch; (void)nslots; (void)direct; (void)ndirect; (void)xr; return FALSE; }
ULONG *dspmp3_xr(int i) { (void)i; return NULL; }
void dspmp3_xr_stop(LONG *overlap) { (void)overlap; }
void dspmp3_overlap_out(LONG *overlap) { (void)overlap; }
void dspmp3_abandon(void) {}
const WORD *dspmp3_result(int wait, int *nslots, int *ndirect) { (void)wait; (void)nslots; (void)ndirect; return NULL; }
void dspmp3_release(void) {}
void dspmp3_reset(void) {}
void dspmp3_describe(char *out, int n) { if (n) out[0] = 0; }
BOOL dspmp3_dead(void) { return TRUE; }
int dspmp3_busy(void) { return -1; }

#endif
