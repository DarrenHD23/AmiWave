/*
 * MHITest - checks whether an MHI driver will start a decoder, the way
 * AmiWave asks for one. Run it from a Shell:
 *
 *     MHITest                      (tries LIBS:MHI/mhimdev.library)
 *     MHITest LIBS:MHI/mhiz3660.library
 *     MHITest LIBS:MHI/mhimdev.library Music:song.mp3   (also plays it)
 *
 * It tries three ways: from the Shell itself, from a new process started
 * like AmiWave's player, and from a new process that also opens the
 * driver itself (which is what AmiWave does).
 */
#include <exec/types.h>
#include <exec/libraries.h>
#include <exec/tasks.h>
#include <dos/dos.h>
#include <dos/dostags.h>
#include <exec/memory.h>
#include <proto/exec.h>
#include <proto/dos.h>
#include <stdio.h>
#include <string.h>
#include "mhi.h"

static const char *libname;
static struct Library *shared_base;
static volatile int child_result;
static struct Task *parent;
static BYTE done_sig;
static int child_opens;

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

/* plays secs seconds of the file through the driver, queueing 16 KB
   buffers the way AmiWave does; vol < 0 leaves the volume alone */
static void play_test(struct Library *b, const char *file, int secs, int vol, const char *what)
{
    enum { NB = 8, SZ = 16384 };
    UBYTE *buf[NB];
    int used[NB], i, t, queued = 0, played = 0, started = 0;
    BYTE sig = AllocSignal(-1);
    BPTR fh = Open((STRPTR)file, MODE_OLDFILE);
    APTR h = NULL;
    printf("  %s\n", what);
    for (i = 0; i < NB; i++) { buf[i] = AllocVec(SZ, MEMF_PUBLIC); used[i] = 0; }
    if (!fh) { printf("    can't open the file\n"); goto out; }
    if (sig < 0 || !buf[NB - 1]) { printf("    out of memory or signals\n"); goto out; }
    h = mhi_alloc_decoder(b, FindTask(NULL), 1UL << sig);
    if (!h) { printf("    decoder REFUSED\n"); goto out; }
    if (vol >= 0) mhi_set_param(b, h, MHIP_VOLUME, (ULONG)vol);
    for (t = 0; t < secs * 25; t++) {
        APTR e;
        while ((e = mhi_get_empty(b, h)) != NULL)
            for (i = 0; i < NB; i++) if (buf[i] == e && used[i]) { used[i] = 0; queued--; played++; }
        for (i = 0; i < NB; i++) {
            LONG n;
            if (used[i]) continue;
            n = Read(fh, buf[i], SZ);
            if (n <= 0) break;
            if (!mhi_queue_buffer(b, h, buf[i], (ULONG)n)) { printf("    QueueBuffer refused\n"); break; }
            used[i] = 1; queued++;
        }
        if (!started && queued >= NB / 2) { mhi_play(b, h); started = 1; }
        if (t % 25 == 0)
            printf("    %2ds: status %lu, %d buffers queued, %d played\n", t / 25,
                   (unsigned long)mhi_get_status(b, h), queued, played);
        Delay(2);
    }
out:
    if (h) { mhi_stop(b, h); Delay(3); mhi_free_decoder(b, h); }
    if (fh) Close(fh);
    for (i = 0; i < NB; i++) if (buf[i]) FreeVec(buf[i]);
    if (sig >= 0) FreeSignal(sig);
}

int main(int argc, char **argv)
{
    struct Library *b;
    const char *s;
    libname = argc > 1 ? argv[1] : "LIBS:MHI/mhimdev.library";
    printf("MHITest: %s\n", libname);
    b = OpenLibrary((STRPTR)libname, 0);
    if (!b) { printf("  the driver doesn't open\n"); return 10; }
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

    try_alloc(b, "1. from this Shell:");
    if (done_sig >= 0) {
        try_child(0, "2. from a new process:");
        try_child(1, "3. new process opening the driver:");
    }
    try_alloc(b, "4. from this Shell again:");
    if (argc > 2) {
        printf("Listen to each part:\n");
        play_test(b, argv[2], 6, -1, "A. 6 s, volume left as the driver has it");
        play_test(b, argv[2], 6, 100, "B. 6 s, volume set to 100 (full)");
        play_test(b, argv[2], 6, 64, "C. 6 s, volume set to 64 (as AmiWave at 64%)");
    }
    if (done_sig >= 0) FreeSignal(done_sig);
    CloseLibrary(b);
    return 0;
}
