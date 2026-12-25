/*
 * MHITest - checks whether an MHI driver will start a decoder, the way
 * AmiWave asks for one. Run it from a Shell:
 *
 *     MHITest                      (tries LIBS:MHI/mhimdev.library)
 *     MHITest LIBS:MHI/mhiz3660.library
 *     MHITest LIBS:MHI/mhimdev.library Music:song.mp3   (also plays it:
 *         a new decoder, after MHIStop, and another new decoder)
 *
 * It tries three ways: from the Shell itself, from a new process started
 * like AmiWave's player, and from a new process that also opens the
 * driver itself (which is what AmiWave does).
 */
#include <exec/types.h>
#include <exec/libraries.h>
#include <exec/execbase.h>
#include <exec/tasks.h>
#include <dos/dos.h>
#include <dos/dostags.h>
#include <exec/memory.h>
#include <proto/exec.h>
#include <proto/dos.h>
#include <stdio.h>
#include <string.h>
#include "mhi.h"
#include "awversion.h"

static const char version[] __attribute__((used)) = AW_VERSTAG("MHITest") " part of AmiWave";

static const char *libname;
static struct Library *shared_base;
static volatile int child_result;
static struct Task *parent;
static BYTE done_sig;
static int child_opens;

/* timing: wall clock in 1/50 s, and a ticker process that counts while
   other tasks can run, so a frozen system (Forbid) shows as missing ticks */
static volatile ULONG ticker_count;
static volatile int ticker_stop, ticker_gone;

static ULONG ticks_now(void)
{
    struct DateStamp ds;
    DateStamp(&ds);
    return (ULONG)ds.ds_Days * 4320000UL + (ULONG)ds.ds_Minute * 3000UL + (ULONG)ds.ds_Tick;
}

static void ticker(void)
{
    while (!ticker_stop) { Delay(1); ticker_count++; }
    Forbid();
    ticker_gone = 1;
}

static void timed(const char *what, ULONG t0, ULONG c0)
{
    ULONG dt = ticks_now() - t0, ran = ticker_count - c0;
    printf("  %-34s %lu.%02lu s", what, dt / 50, (dt % 50) * 2);
    if (dt >= 25) {
        ULONG frozen = dt > ran ? dt - ran : 0;
        if (frozen * 4 >= dt * 3) printf(" - the whole Amiga was stopped");
        else if (frozen * 4 >= dt) printf(" - the Amiga was stopped %lu.%01lu s of it", frozen / 50, (frozen % 50) / 5);
        else printf(" - other programs kept running");
    }
    printf("\n");
}

static int try_alloc(struct Library *b, const char *how)
{
    BYTE sig = AllocSignal(-1);
    APTR h;
    if (sig < 0) { printf("  %-34s no free signal\n", how); return 0; }
    h = mhi_alloc_decoder(b, FindTask(NULL), 1UL << sig);
    if (h) {
        printf("  %-34s OK (decoder %08lx, signal %d)\n", how, (unsigned long)h, (int)sig);
        Delay(5);
        mhi_free_decoder(b, h);
        Delay(5);
    } else
        printf("  %-34s REFUSED (signal %d)\n", how, (int)sig);
    FreeSignal(sig);
    return h != NULL;
}

static void child(void)
{
    struct Library *b = shared_base;
    int r = -1;
    if (child_opens) b = OpenLibrary((STRPTR)libname, 0);
    if (b) {
        BYTE sig = AllocSignal(-1);
        if (sig >= 0) {
            APTR h = mhi_alloc_decoder(b, FindTask(NULL), 1UL << sig);
            r = h != NULL;
            if (h) { Delay(5); mhi_free_decoder(b, h); Delay(5); }
            FreeSignal(sig);
        } else r = -2;
        if (child_opens) CloseLibrary(b);
    }
    Forbid();
    child_result = r;
    Signal(parent, 1UL << done_sig);
}

static void try_child(int opens, const char *how)
{
    struct Process *p;
    child_opens = opens;
    child_result = -9;
    SetSignal(0, 1UL << done_sig);
    p = CreateNewProcTags(NP_Entry, (ULONG)child, NP_Name, (ULONG)"MHITest child",
                          NP_StackSize, 65536, NP_Priority, 1, TAG_DONE);
    if (!p) { printf("  %-34s couldn't start a process\n", how); return; }
    Wait(1UL << done_sig);
    Delay(10);
    if (child_result == 1) printf("  %-34s OK\n", how);
    else if (child_result == 0) printf("  %-34s REFUSED\n", how);
    else if (child_result == -1) printf("  %-34s driver didn't open there\n", how);
    else printf("  %-34s failed (%d)\n", how, child_result);
}

/* how a driver behaves over a decoder's life: the time each MHIQueueBuffer
   takes, whether it plays on after MHIStop, and what a new decoder costs */
enum { NB = 8, SZ = 16384 };
static UBYTE *tbuf[NB];
static int tused[NB];

static int run_part(struct Library *b, APTR h, BPTR fh, int secs, const char *what)
{
    int i, t, queued = 0, played = 0, started = 0, slow = 0;
    ULONG first = 0, worst = 0, calls = 0;
    printf("  %s\n", what);
    for (i = 0; i < NB; i++) tused[i] = 0;
    for (t = 0; t < secs * 25; t++) {
        APTR e;
        while ((e = mhi_get_empty(b, h)) != NULL)
            for (i = 0; i < NB; i++) if (tbuf[i] == e && tused[i]) { tused[i] = 0; queued--; played++; }
        for (i = 0; i < NB; i++) {
            LONG n;
            ULONG q, ok;
            if (tused[i]) continue;
            n = Read(fh, tbuf[i], SZ);
            if (n <= 0) break;
            q = ticks_now();
            ok = mhi_queue_buffer(b, h, tbuf[i], (ULONG)n);
            q = ticks_now() - q;
            if (!calls) first = q;
            if (q > worst) worst = q;
            if (q >= 5) slow++;
            calls++;
            if (!ok) { printf("    QueueBuffer refused\n"); break; }
            tused[i] = 1; queued++;
            if (!started) { mhi_play(b, h); started = 1; }      /* play from the first buffer */
        }
        Delay(2);
    }
    printf("    first QueueBuffer %lu.%02lu s, slowest %lu.%02lu s, %d of %lu took 0.1 s or more\n",
           first / 50, (first % 50) * 2, worst / 50, (worst % 50) * 2, slow, calls);
    printf("    %d buffers played (16 KB each), status %lu\n", played, (unsigned long)mhi_get_status(b, h));
    return played;
}

static void life_test(struct Library *b, const char *file)
{
    BYTE sig = AllocSignal(-1);
    BPTR fh = Open((STRPTR)file, MODE_OLDFILE);
    APTR h = NULL;
    ULONG t0;
    int i;
    printf("Playing %s (listen):\n", file);
    for (i = 0; i < NB; i++) tbuf[i] = AllocVec(SZ, MEMF_PUBLIC);
    if (!fh) { printf("  can't open the file\n"); goto out; }
    if (sig < 0 || !tbuf[NB - 1]) { printf("  out of memory or signals\n"); goto out; }
    h = mhi_alloc_decoder(b, FindTask(NULL), 1UL << sig);
    if (!h) { printf("  decoder REFUSED\n"); goto out; }
    run_part(b, h, fh, 8, "A. a new decoder, 8 s");
    mhi_stop(b, h);
    Seek(fh, 0, OFFSET_BEGINNING);
    run_part(b, h, fh, 8, "B. MHIStop, then the same decoder from the start again, 8 s");
    mhi_stop(b, h);
    Delay(3);
    t0 = ticks_now();
    mhi_free_decoder(b, h);
    h = mhi_alloc_decoder(b, FindTask(NULL), 1UL << sig);
    printf("  (freeing and getting a new decoder took %lu.%02lu s)\n", (ticks_now() - t0) / 50, ((ticks_now() - t0) % 50) * 2);
    if (!h) { printf("  the new decoder was REFUSED\n"); goto out; }
    Seek(fh, 0, OFFSET_BEGINNING);
    run_part(b, h, fh, 8, "C. another new decoder, 8 s");
    /* what AmiWave sends: volume, and a flat equaliser if the driver has one */
    mhi_stop(b, h);
    mhi_set_param(b, h, MHIP_VOLUME, 87);
    if (mhi_query(b, MHIQ_10_BAND_EQ) == 1) {
        int k;
        for (k = 0; k < MHI_EQ_BANDS; k++) mhi_set_param(b, h, mhi_eq_band[k], 50);
    }
    if (mhi_query(b, MHIQ_PREFACTOR_CONTROL) == 1) mhi_set_param(b, h, MHIP_PREFACTOR, 50);
    printf("  (10-band EQ %s, prefactor %s)\n", mhi_query(b, MHIQ_10_BAND_EQ) == 1 ? "yes" : "no",
           mhi_query(b, MHIQ_PREFACTOR_CONTROL) == 1 ? "yes" : "no");
    Seek(fh, 0, OFFSET_BEGINNING);
    run_part(b, h, fh, 8, "D. the same decoder with AmiWave's settings (volume 87, flat EQ), 8 s");
out:
    if (h) { mhi_stop(b, h); Delay(3); mhi_free_decoder(b, h); }
    if (fh) Close(fh);
    for (i = 0; i < NB; i++) if (tbuf[i]) FreeVec(tbuf[i]);
    if (sig >= 0) FreeSignal(sig);
}

int main(int argc, char **argv)
{
    struct Library *b;
    const char *s;
    ULONG t0, c0;
    struct Process *tp;
    libname = argc > 1 ? argv[1] : "LIBS:MHI/mhimdev.library";
    printf("MHITest: %s\n", libname);
    {
        const char *f = strrchr(libname, '/'), *c = strrchr(libname, ':');
        struct Library *in;
        if (!f || (c && c > f)) f = c;
        f = f ? f + 1 : libname;
        Forbid();
        in = (struct Library *)FindName(&SysBase->LibList, (STRPTR)f);
        Permit();
        printf("  %s\n", in ? "already in memory" : "not in memory yet (loads from disk)");
    }
    tp = CreateNewProcTags(NP_Entry, (ULONG)ticker, NP_Name, (ULONG)"MHITest ticker",
                           NP_Priority, 0, TAG_DONE);
    Delay(5);
    t0 = ticks_now(); c0 = ticker_count;
    b = OpenLibrary((STRPTR)libname, 0);
    timed("opening the driver took", t0, c0);
    if (!b) { printf("  the driver doesn't open\n"); goto end; }
    printf("  version %d.%d, open count %d\n", b->lib_Version, b->lib_Revision, b->lib_OpenCnt);
    s = (const char *)mhi_query(b, MHIQ_DECODER_NAME);
    if (s) printf("  decoder name: %s\n", s);
    s = (const char *)mhi_query(b, MHIQ_DECODER_NAME + 1);
    if (s) printf("  version text: %s\n", s);
    s = (const char *)mhi_query(b, MHIQ_DECODER_NAME + 2);
    if (s) printf("  author: %s\n", s);

    {
        char ev[80];
        LONG n = GetVar((STRPTR)"MHIMDEV", (STRPTR)ev, sizeof(ev), 0);
        if (n > 0) printf("  ENV:MHIMDEV = %s\n", ev);
        else printf("  ENV:MHIMDEV is not set (mhimdev needs it, e.g. dsp3210mpeg.device 0)\n");
    }
    parent = FindTask(NULL);
    done_sig = AllocSignal(-1);
    shared_base = b;

    t0 = ticks_now(); c0 = ticker_count;
    try_alloc(b, "1. from this Shell:");
    timed("   (the first decoder took)", t0, c0);
    if (done_sig >= 0) {
        try_child(0, "2. from a new process:");
        try_child(1, "3. new process opening the driver:");
    }
    try_alloc(b, "4. from this Shell again:");
    if (argc > 2) life_test(b, argv[2]);
    if (done_sig >= 0) FreeSignal(done_sig);
    t0 = ticks_now(); c0 = ticker_count;
    CloseLibrary(b);
    timed("closing the driver took", t0, c0);
end:
    if (tp) { ticker_stop = 1; while (!ticker_gone) Delay(2); }
    return b ? 0 : 10;
}
