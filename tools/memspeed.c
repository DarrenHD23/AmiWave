/*
 * MemSpeed - how fast the CPU reads and writes each kind of memory.
 * Part of AmiWave: it decides how the 68k and the DSP3210 should share
 * MP3 decoding, since everything they pass goes through memory both reach.
 *
 *     MemSpeed
 *
 * Lists the memory regions, then times longword writes, reads and copies
 * in Chip RAM, in Fast RAM, and in any 32-bit RAM on the motherboard.
 * With a DSP3210 and MemSpeed.dsp next to it, it then has the DSP read and
 * write every region too, and checks the DSP got the right data.
 */
#include <exec/types.h>
#include <exec/memory.h>
#include <exec/execbase.h>
#include <devices/timer.h>
#include <proto/exec.h>
#include <proto/timer.h>
#include <proto/dos.h>
#include <exec/io.h>
#include <exec/lists.h>
#include <clib/alib_protos.h>
#include <stdio.h>
#include <string.h>
#include "awversion.h"

static const char version[] __attribute__((used)) = AW_VERSTAG("MemSpeed") " part of AmiWave";

struct Device *TimerBase;
static ULONG efreq;

static ULONG eclock(void)
{
    struct EClockVal ev;
    efreq = ReadEClock(&ev);
    return ev.ev_lo;
}

#define BLOCK (64 * 1024)
#define REPS  16       /* 16 x 64 KB = 1 MB */

static volatile ULONG sink;

static void test(const char *name, volatile ULONG *p)
{
    ULONG t0, t1, i, r, s = 0;
    volatile ULONG *q;
    ULONG mw, mr, mc, ns_l;     /* MB/s x 10 (REPS blocks = 1 MB), ns per long */
    static ULONG src[BLOCK / 4];

    Forbid();
    t0 = eclock();
    for (r = 0; r < REPS; r++)
        for (q = p, i = BLOCK / 16; i; i--) { q[0] = i; q[1] = i; q[2] = i; q[3] = i; q += 4; }
    t1 = eclock();
    Permit();
    mw = (ULONG)((unsigned long long)efreq * 10 / (t1 - t0 ? t1 - t0 : 1));

    Forbid();
    t0 = eclock();
    for (r = 0; r < REPS; r++)
        for (q = p, i = BLOCK / 16; i; i--) { s += q[0] + q[1] + q[2] + q[3]; q += 4; }
    t1 = eclock();
    Permit();
    sink = s;
    mr = (ULONG)((unsigned long long)efreq * 10 / (t1 - t0 ? t1 - t0 : 1));
    ns_l = (ULONG)((unsigned long long)(t1 - t0) * 1000000000ULL / ((unsigned long long)efreq * (BLOCK / 4 * REPS)));

    Forbid();
    t0 = eclock();
    for (r = 0; r < REPS; r++) CopyMemQuick(src, (APTR)p, BLOCK);
    t1 = eclock();
    Permit();
    mc = (ULONG)((unsigned long long)efreq * 10 / (t1 - t0 ? t1 - t0 : 1));

    printf("%-26s write %4lu.%lu MB/s  read %4lu.%lu MB/s (%lu ns/long)  copy in %4lu.%lu MB/s\n",
           name, mw / 10, mw % 10, mr / 10, mr % 10, ns_l, mc / 10, mc % 10);
}

/* ---- the DSP side: dsp3210.device / dsp3210.library, as src/dspvis.c ---- */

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
#define OC_RAM0   0x5003F000UL          /* 4 KB of the DSP's on-chip RAM */
#define OC_LONGS  1024

struct GlobSymHeader { ULONG d32_GSID; APTR d32_UserSymbols; struct MinList d32_Symbols; };
struct ProbeIn { ULONG seq, src, dst, count, passes, sstep, dstep; };
struct ProbeOut { ULONG status, seq; };

static struct Library *DSP3210Base;
static struct MsgPort *dport;
static struct IOStdReq *dreq;
static int ddev;
static APTR dmod;
static struct GlobSymHeader dsym;
static volatile struct ProbeIn *pin;
static volatile struct ProbeOut *pout;
static ULONG pseq;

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

static BYTE dcmd(UWORD cmd, APTR data)
{
    dreq->io_Command = cmd; dreq->io_Flags = IOF_QUICK; dreq->io_Data = data;
    dreq->io_Offset = 0; dreq->io_Length = 0;
    DoIO((struct IORequest *)dreq);
    return dreq->io_Error;
}

static ULONG pstatus(void)
{
    CacheClearE((APTR)pout, sizeof(*pout), CACRF_ClearD);
    return pout->status;
}

static void dsp_close(void)
{
    if (ddev) {
        dcmd(DSP_HALT, NULL);
        if (dmod && DSP3210Base) DSPUnloadMod(dmod, dreq->io_Unit);
    }
    if (DSP3210Base) { DSPFreeAllSymbolTables(&dsym); CloseLibrary(DSP3210Base); }
    if (ddev) CloseDevice((struct IORequest *)dreq);
    if (dreq) DeleteIORequest((struct IORequest *)dreq);
    if (dport) DeleteMsgPort(dport);
    DSP3210Base = NULL; dreq = NULL; dport = NULL; ddev = 0; dmod = NULL;
}

static const char *dsp_open(void)
{
    ULONG entry;
    int i;
    BPTR l = Lock((STRPTR)"PROGDIR:MemSpeed.dsp", ACCESS_READ);
    if (!l) return "MemSpeed.dsp is missing";
    UnLock(l);
    dport = CreateMsgPort();
    if (dport) dreq = (struct IOStdReq *)CreateIORequest(dport, sizeof(struct IOStdReq));
    if (!dreq) return "out of memory";
    if (OpenDevice((STRPTR)"dsp3210.device", 0xffff, (struct IORequest *)dreq, DSPF_EXCLUSIVE))
        return "no DSP3210, or it is in use (quit AmiWave first)";
    ddev = 1;
    DSP3210Base = OpenLibrary((STRPTR)"dsp3210.library", 7);
    if (!DSP3210Base) return "dsp3210.library 7+ is missing";
    if (dcmd(DSP_INIT, NULL)) return "DSP_INIT failed";
    memset(&dsym, 0, sizeof(dsym));
    dsym.d32_GSID = DSP3210_GSYMTABLEID;
    NewList((struct List *)&dsym.d32_Symbols);
    dmod = DSPLoadModChip("PROGDIR:MemSpeed.dsp", &dsym, dreq->io_Unit);
    if ((ULONG)dmod & 1) { dmod = NULL; return "can't load MemSpeed.dsp"; }
    entry = DSPFindSymbol(&dsym, "probemain");
    pin = (struct ProbeIn *)DSPFindSymbol(&dsym, "data_input");
    pout = (struct ProbeOut *)DSPFindSymbol(&dsym, "data_output");
    if (!entry || !pin || !pout) return "MemSpeed.dsp is damaged";
    pout->status = 0;
    CacheClearE((APTR)pout, sizeof(*pout), CACRF_ClearD);
    if (dcmd(DSP_SETSTARTADDR, (APTR)entry) || dcmd(DSP_START, NULL)) return "the DSP did not start";
    for (i = 0; i < 50 && pstatus() != ST_BOOTED; i++) Delay(1);
    if (pout->status != ST_BOOTED) return "the DSP did not answer";
    return NULL;
}

/* the DSP copies passes x 4 KB; returns E-clock ticks, 0 no answer, 1 crashed */
static ULONG dsp_copy(ULONG src, ULONG dst, int passes, ULONG sstep, ULONG dstep)
{
    ULONG t0, t;
    pin->seq = ++pseq; pin->src = src; pin->dst = dst; pin->count = OC_LONGS - 1;
    pin->passes = (ULONG)(passes - 2); pin->sstep = sstep; pin->dstep = dstep;
    pout->status = 0;
    CacheClearE((APTR)pin, sizeof(*pin), CACRF_ClearD);
    CacheClearE((APTR)pout, sizeof(*pout), CACRF_ClearD);
    t0 = eclock();
    dcmd(DSP_TRIGGERINT1, NULL);
    for (;;) {
        ULONG st = pstatus();
        t = eclock() - t0;
        if (st == ST_DONE && pout->seq == pseq) return t < 2 ? 2 : t;
        if (st == ST_DEAD) return 1;
        if (t > efreq * 3) return 0;
    }
}

static ULONG pat(ULONG i, ULONG seed) { return (i * 2654435761UL) ^ seed; }

/* the DSP reads 64 KB at buf, then writes 64 KB there; checks both */
static int dsp_test(const char *name, ULONG *buf, ULONG *chk, ULONG seed)
{
    ULONG t, i, rd, wr, bad = 0, last = BLOCK / 4 - OC_LONGS;
    printf("%-26s ", name);
    Flush(Output());
    for (i = 0; i < BLOCK / 4; i++) buf[i] = pat(i, seed);
    CacheClearE(buf, BLOCK, CACRF_ClearD);
    t = dsp_copy((ULONG)buf, OC_RAM0, BLOCK / 4096, 4096, 0);
    if (t <= 1) { printf("DSP %s reading it\n", t ? "crashed" : "hung"); return 0; }
    rd = (ULONG)((unsigned long long)efreq * 10 * BLOCK / 1048576 / t);
    /* what reached the DSP: its on-chip copy back to Chip RAM */
    if (dsp_copy(OC_RAM0, (ULONG)chk, 1, 0, 0) <= 1) { printf("DSP stopped\n"); return 0; }
    CacheClearE(chk, OC_LONGS * 4, CACRF_ClearD);
    for (i = 0; i < OC_LONGS; i++) if (chk[i] != pat(last + i, seed)) bad++;
    t = dsp_copy(OC_RAM0, (ULONG)buf, BLOCK / 4096, 0, 4096);
    if (t <= 1) { printf("read %lu.%lu MB/s, DSP %s writing it\n", rd / 10, rd % 10, t ? "crashed" : "hung"); return 0; }
    wr = (ULONG)((unsigned long long)efreq * 10 * BLOCK / 1048576 / t);
    CacheClearE(buf, BLOCK, CACRF_ClearD);
    for (i = 0; i < BLOCK / 4; i++) if (buf[i] != pat(last + (i % OC_LONGS), seed)) bad++;
    printf("DSP read %4lu.%lu MB/s  write %4lu.%lu MB/s  %s\n", rd / 10, rd % 10, wr / 10, wr % 10,
           bad ? "WRONG DATA: the DSP can't really reach it" : "data OK");
    return 1;
}

static void dsp_tests(void)
{
    struct MemHeader *mh;
    ULONG *chip, *chk;
    const char *err;
    int n = 0, k;
    struct { struct MemHeader *mh; ULONG *buf; char name[40]; int accel; } r[8];

    printf("\nThe DSP3210:\n");
    err = dsp_open();
    if (err) { printf("  skipped: %s\n", err); dsp_close(); return; }
    chip = AllocVec(BLOCK, MEMF_CHIP);
    chk = AllocVec(OC_LONGS * 4, MEMF_CHIP);
    if (chip && chk) {
        /* a block in each Fast RAM region: the motherboard's first, the
           accelerator's last */
        Forbid();
        for (mh = (struct MemHeader *)SysBase->MemList.lh_Head; mh->mh_Node.ln_Succ && n < 8;
             mh = (struct MemHeader *)mh->mh_Node.ln_Succ) {
            ULONG lo = (ULONG)mh->mh_Lower;
            if ((mh->mh_Attributes & MEMF_CHIP) || mh->mh_Free < BLOCK + 64) continue;
            if (lo >= 0x10000000UL) continue;   /* Zorro III space: the DSP hangs the machine there */
            r[n].buf = Allocate(mh, BLOCK);
            if (!r[n].buf) continue;
            r[n].mh = mh;
            r[n].accel = !(lo >= 0x07000000UL && lo < 0x08000000UL);
            sprintf(r[n].name, "%s %08lx", r[n].accel ? "Fast RAM at" : "Motherboard RAM", lo & ~0xffffUL);
            n++;
        }
        Permit();
        if (dsp_test("Chip RAM", chip, chk, 0x5a5a1234UL)) {
            int ok = 1;
            for (k = 0; k < n && ok; k++) if (!r[k].accel) ok = dsp_test(r[k].name, r[k].buf, chk, 0x13572468UL + k);
            if (ok) for (k = 0; k < n; k++) if (r[k].accel) {
                if (!dsp_test(r[k].name, r[k].buf, chk, 0x2468ace0UL + k)) break;
            }
        }
        Forbid();
        for (k = 0; k < n; k++) Deallocate(r[k].mh, r[k].buf, BLOCK);
        Permit();
    }
    if (chip) FreeVec(chip);
    if (chk) FreeVec(chk);
    dsp_close();
}

int main(void)
{
    struct timerequest tr;
    struct MemHeader *mh;
    APTR chip, fast, mobo = NULL;

    memset(&tr, 0, sizeof(tr));
    if (OpenDevice((STRPTR)TIMERNAME, UNIT_ECLOCK, (struct IORequest *)&tr, 0)) {
        printf("MemSpeed: no timer.device\n");
        return 20;
    }
    TimerBase = tr.tr_node.io_Device;

    printf("Memory regions:\n");
    Forbid();
    for (mh = (struct MemHeader *)SysBase->MemList.lh_Head; mh->mh_Node.ln_Succ;
         mh = (struct MemHeader *)mh->mh_Node.ln_Succ) {
        ULONG lo = (ULONG)mh->mh_Lower, hi = (ULONG)mh->mh_Upper;
        printf("  %08lx-%08lx %6lu KB  pri %3d  %s%s%s  %s\n", lo, hi, (hi - lo) >> 10,
               mh->mh_Node.ln_Pri,
               (mh->mh_Attributes & MEMF_CHIP) ? "chip " : "",
               (mh->mh_Attributes & MEMF_FAST) ? "fast " : "",
               (mh->mh_Attributes & MEMF_24BITDMA) ? "24bit " : "",
               mh->mh_Node.ln_Name ? mh->mh_Node.ln_Name : "");
        /* the A3000's own 32-bit RAM sits at 0x07xxxxxx: the DSP3210 can reach it */
        if (!mobo && lo >= 0x07000000UL && hi <= 0x08000000UL && mh->mh_Free >= BLOCK + 64)
            mobo = Allocate(mh, BLOCK);
    }
    Permit();
    printf("\n");

    chip = AllocVec(BLOCK, MEMF_CHIP);
    fast = AllocVec(BLOCK, MEMF_FAST);
    if (chip) test("Chip RAM", chip);
    if (fast) test("Fast RAM (where AmiWave runs)", fast);
    if (mobo) {
        test("Motherboard 32-bit RAM", mobo);
        Forbid();
        for (mh = (struct MemHeader *)SysBase->MemList.lh_Head; mh->mh_Node.ln_Succ;
             mh = (struct MemHeader *)mh->mh_Node.ln_Succ)
            if ((ULONG)mobo >= (ULONG)mh->mh_Lower && (ULONG)mobo < (ULONG)mh->mh_Upper) {
                Deallocate(mh, mobo, BLOCK);
                break;
            }
        Permit();
    } else
        printf("%-26s none free (the DSP could use it if present)\n", "Motherboard 32-bit RAM");
    if (chip) FreeVec(chip);
    if (fast) FreeVec(fast);
    dsp_tests();
    CloseDevice((struct IORequest *)&tr);
    return 0;
}
