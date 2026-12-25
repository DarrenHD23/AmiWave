/*
 * MemSpeed - how fast the CPU reads and writes each kind of memory.
 * Part of AmiWave: it decides how the 68k and the DSP3210 should share
 * MP3 decoding, since everything they pass goes through memory both reach.
 *
 *     MemSpeed
 *
 * Lists the memory regions, then times longword writes, reads and copies
 * in Chip RAM, in Fast RAM, and in any 32-bit RAM on the motherboard.
 */
#include <exec/types.h>
#include <exec/memory.h>
#include <exec/execbase.h>
#include <devices/timer.h>
#include <proto/exec.h>
#include <proto/timer.h>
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
    CloseDevice((struct IORequest *)&tr);
    return 0;
}
