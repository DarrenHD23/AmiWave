/*
 * AmiWave - Paula to AHI
 *
 * dsp3210mpeg.device decodes on the DSP3210 and plays the result itself
 * through audio.device: all four Paula channels, the high byte of each
 * sample on one channel per side at volume 64 and the low byte on the
 * other at volume 1 (14-bit), two CMD_WRITE requests per channel in turn.
 *
 * With this on, audio.device's BeginIO and AbortIO are patched (through
 * two little jump stubs that stay behind when AmiWave quits, pointing back
 * at the original). CMD_WRITEs from the device's play task (its name has
 * "DSP3210" in it) don't reach Paula: a process here mixes the four
 * channels back into 16-bit stereo and plays them through ahi.device, and
 * gives each request back once its sound is queued, with at most two AHI
 * buffers in flight - so the device runs at AHI's pace. Everything else,
 * and every other program, goes to the real audio.device as before.
 *
 * Only the 68k builds have Paula; elsewhere this does nothing.
 */
#include <exec/types.h>
#include <exec/memory.h>
#include <exec/io.h>
#include <exec/devices.h>
#include <exec/execbase.h>
#include <exec/errors.h>
#include <dos/dos.h>
#include <dos/dostags.h>
#include <devices/timer.h>
#include <proto/exec.h>
#include <proto/dos.h>
#include <string.h>
#include <stdio.h>

#include "platform.h"
#include "paula2ahi.h"

#if defined(__mc68000__) && !defined(__AROS__) && !defined(__amigaos4__) && !defined(__MORPHOS__)

/* ---- audio.device, as much as is needed (devices/audio.h) ---- */
struct P2AIOAudio {
    struct IORequest ioa_Request;
    WORD             ioa_AllocKey;
    UBYTE           *ioa_Data;
    ULONG            ioa_Length;
    UWORD            ioa_Period;
    UWORD            ioa_Volume;
    UWORD            ioa_Cycles;
    struct Message   ioa_WriteMsg;
};
#define P2A_ADCMD_FREE    (CMD_NONSTD + 0)
#define P2A_ADCMD_FINISH  (CMD_NONSTD + 2)

/* ---- ahi.device (the same as the player's) ---- */
struct P2AAHIRequest {
    struct IOStdReq       ahir_Std;
    UWORD                 ahir_Version;
    UWORD                 ahir_Pad1;
    ULONG                 ahir_Private[2];
    ULONG                 ahir_Type;
    ULONG                 ahir_Frequency;
    LONG                  ahir_Volume;
    LONG                  ahir_Position;
    struct P2AAHIRequest *ahir_Link;
};
#define P2A_AHIST_S16S 3UL

#define BLOCK_FRAMES 8192           /* one AHI buffer: ~0.19 s at 44.1 kHz */
#define NBLK         2              /* in flight at once (more can lose requests) */

static struct Device *audio_dev;
static struct P2AIOAudio *open_req;  /* keeps audio.device open while patched */
static UWORD *stub_begin, *stub_abort;  /* "jmp addr" stubs the vectors point at */
static APTR orig_begin, orig_abort;
static volatile int diverting;      /* 0: the stubs only pass everything on */
static struct List chan[4];          /* writes waiting, per Paula channel */
static ULONG head_off[4];            /* bytes of the first one already mixed */
static volatile ULONG active_mask;   /* channels the device writes to */
static struct Task *mixer;
static volatile int mixer_quit, mixer_running, mixer_began;
static BYTE mixer_sig = -1;
static volatile unsigned long played;
static volatile unsigned long n_in, n_sent, n_back, n_lost;    /* for Show timings */

static ULONG ticks(void)                /* 1/50 s, from the DOS clock */
{
    struct DateStamp ds;
    DateStamp(&ds);
    return (ULONG)ds.ds_Days * 4320000UL + (ULONG)ds.ds_Minute * 3000 + (ULONG)ds.ds_Tick;
}

static void call_begin(struct IORequest *io, struct Device *dev)
{
    register struct IORequest *a1 __asm("a1") = io;
    register struct Device *a6 __asm("a6") = dev;
    register APTR a0 __asm("a0") = orig_begin;
    __asm volatile ("jsr (%2)" : "+r"(a1), "+r"(a6), "+r"(a0) : : "d0", "d1", "memory", "cc");
}

static LONG call_abort(struct IORequest *io, struct Device *dev)
{
    register struct IORequest *a1 __asm("a1") = io;
    register struct Device *a6 __asm("a6") = dev;
    register APTR a0 __asm("a0") = orig_abort;
    register LONG d0 __asm("d0");
    __asm volatile ("jsr (%3)" : "=r"(d0), "+r"(a1), "+r"(a6), "+r"(a0) : : "d1", "memory", "cc");
    return d0;
}

static int from_dsp_task(void)
{
    struct Task *t = FindTask(NULL);
    const char *n = t ? (const char *)t->tc_Node.ln_Name : NULL;
    return n && strstr(n, "DSP3210") != NULL;
}

static int chan_of(struct IORequest *io)
{
    ULONG m = (ULONG)(aw_uptr)io->io_Unit & 15;
    int c;
    for (c = 0; c < 4; c++) if (m & (1UL << c)) return c;
    return -1;
}

/* gives back every waiting write of the channels in mask (Forbid held) */
static void abort_chans(ULONG mask)
{
    int c;
    for (c = 0; c < 4; c++) {
        struct Node *n;
        if (!(mask & (1UL << c))) continue;
        while ((n = RemHead(&chan[c]))) {
            struct IORequest *io = (struct IORequest *)n;
            io->io_Error = IOERR_ABORTED;
            ReplyMsg(&io->io_Message);
        }
        head_off[c] = 0;
    }
}

static void p2a_beginio(struct IORequest *io __asm("a1"), struct Device *dev __asm("a6"))
{
    if (diverting && from_dsp_task()) {
        int c = chan_of(io);
        UWORD cmd = io->io_Command;
        if (cmd == CMD_WRITE && c >= 0) {
            io->io_Flags &= ~IOF_QUICK;
            io->io_Error = 0;
            io->io_Message.mn_Node.ln_Type = NT_MESSAGE;
            Forbid();
            AddTail(&chan[c], &io->io_Message.mn_Node);
            active_mask |= 1UL << c;
            n_in++;
            Permit();
            /* the device writes its channels in a row: wake the mixer for
               the last of them only */
            if (mixer && !(active_mask >> (c + 1))) Signal(mixer, 1UL << mixer_sig);
            return;
        }
        if (cmd == CMD_FLUSH || cmd == CMD_RESET || cmd == P2A_ADCMD_FREE || cmd == P2A_ADCMD_FINISH) {
            ULONG m = (ULONG)(aw_uptr)io->io_Unit & 15;
            Forbid();
            abort_chans(m);
            if (cmd != P2A_ADCMD_FINISH) active_mask &= ~m;
            Permit();
        }
    }
    call_begin(io, dev);
}

static LONG p2a_abortio(struct IORequest *io __asm("a1"), struct Device *dev __asm("a6"))
{
    int c;
    Forbid();
    for (c = 0; c < 4; c++) {
        struct Node *n;
        for (n = chan[c].lh_Head; n->ln_Succ; n = n->ln_Succ)
            if (n == &io->io_Message.mn_Node) {
                if (n == chan[c].lh_Head) head_off[c] = 0;
                Remove(n);
                io->io_Error = IOERR_ABORTED;
                ReplyMsg(&io->io_Message);
                Permit();
                return 0;
            }
    }
    Permit();
    return call_abort(io, dev);
}

static void set_stub(UWORD *s, APTR to)
{
    ULONG a = (ULONG)to;
    s[0] = 0x4ef9;                  /* jmp abs.l */
    s[1] = (UWORD)(a >> 16);
    s[2] = (UWORD)a;
    CacheClearU();
}

/* ---- the mixer ------------------------------------------------------- */

static void mixer_entry(void)
{
    struct MsgPort *port = CreateMsgPort();
    struct P2AAHIRequest *req[NBLK] = { 0 }, *open = NULL;
    WORD *buf[NBLK] = { 0 };
    int busy[NBLK] = { 0 }, cur = 0, ahi_open = 0, fill = 0, i;
    ULONG due[NBLK] = { 0 };           /* 1/50 s: by when each should be back */
    struct MsgPort *tport = CreateMsgPort();
    struct timerequest *tr = tport ? (struct timerequest *)CreateIORequest(tport, sizeof(struct timerequest)) : NULL;
    int topen = tr && OpenDevice((STRPTR)TIMERNAME, UNIT_VBLANK, (struct IORequest *)tr, 0) == 0;
    ULONG rate = 0, clock = SysBase->ex_EClockFrequency * 5;   /* the Paula clock */
    ULONG idle = 0, last_mask = 0, stale = 0;
    int quiet = 1;                  /* silence was the last thing sent */

    if (!clock) clock = 3546895;
    mixer_sig = AllocSignal(-1);
    if (port) open = (struct P2AAHIRequest *)CreateIORequest(port, sizeof(struct P2AAHIRequest));
    for (i = 0; i < NBLK; i++) buf[i] = AllocVec(BLOCK_FRAMES * 4, MEMF_PUBLIC);
    mixer = FindTask(NULL);
    mixer_running = 1;
    mixer_began = 1;

    while (!mixer_quit && mixer_sig >= 0 && open && buf[0] && buf[1]) {
        int moved = 0;

        /* AHI buffers that have played. One that is long overdue (AHI can
           lose a request linked to another): taken back, so the sound
           carries on instead of everything waiting for it */
        for (i = 0; i < NBLK; i++)
            if (busy[i]) {
                if (CheckIO((struct IORequest *)req[i])) { WaitIO((struct IORequest *)req[i]); busy[i] = 0; n_back++; }
                else if ((LONG)(ticks() - due[i]) > 0) {
                    AbortIO((struct IORequest *)req[i]);
                    WaitIO((struct IORequest *)req[i]);
                    busy[i] = 0;
                    n_lost++;
                }
            }

        /* mix while every channel the device uses has something waiting
           and there is room in the current buffer */
        if (!busy[cur]) {
            for (;;) {
                struct P2AIOAudio *h[4] = { 0 };
                ULONG m, n = (ULONG)~0, k;
                int c, ok = 1;
                Forbid();
                m = active_mask;
                for (c = 0; c < 4; c++) {
                    if (!(m & (1UL << c))) continue;
                    if (IsListEmpty(&chan[c])) { ok = 0; break; }
                    h[c] = (struct P2AIOAudio *)chan[c].lh_Head;
                    if (h[c]->ioa_Length - head_off[c] < n) n = h[c]->ioa_Length - head_off[c];
                }
                Permit();
                if (!m || !ok) break;
                if (m != last_mask) {
                    /* channels came or went: the device writes all of them
                       in a row, so let it finish before mixing */
                    last_mask = m;
                    Delay(1);
                    continue;
                }
                {   /* the rate: from the first channel's period */
                    for (c = 0; c < 4 && !h[c]; c++) ;
                    if (h[c]->ioa_Period) {
                        ULONG r = clock / h[c]->ioa_Period;
                        if (rate && r != rate && fill) break;   /* send what's there first */
                        rate = r;
                    }
                }
                if (n > (ULONG)(BLOCK_FRAMES - fill)) n = BLOCK_FRAMES - fill;
                if (!n) break;
                if (h[0] && h[1] && h[2] && h[3] &&
                    h[0]->ioa_Volume == 64 && h[1]->ioa_Volume == 64 &&
                    h[2]->ioa_Volume == 1 && h[3]->ioa_Volume == 1) {
                    /* dsp3210mpeg's 14-bit split: the high bytes of the left
                       and right samples on 0 and 1, their low bytes on 2 and
                       3. Put straight back together, they are the decoder's
                       own 16-bit samples - no mixing, nothing lost */
                    UBYTE *o = (UBYTE *)(buf[cur] + fill * 2);
                    const UBYTE *a0 = h[0]->ioa_Data + head_off[0], *a1 = h[1]->ioa_Data + head_off[1];
                    const UBYTE *a2 = h[2]->ioa_Data + head_off[2], *a3 = h[3]->ioa_Data + head_off[3];
                    k = 0;
                    /* The device's buffers are in chip RAM, and every read of
                       it from the CPU card is a slow trip over the A3000's
                       bus: read four samples a time, a longword from each
                       channel, and put the bytes in place with shifts */
                    if (!(((ULONG)a0 | (ULONG)a1 | (ULONG)a2 | (ULONG)a3 | (ULONG)o) & 3)) {
                        const ULONG *p0 = (const ULONG *)a0, *p1 = (const ULONG *)a1;
                        const ULONG *p2 = (const ULONG *)a2, *p3 = (const ULONG *)a3;
                        ULONG *q = (ULONG *)o;
                        for (; k + 4 <= n; k += 4) {
                            ULONG a = *p0++, b = *p2++, c = *p1++, d = *p3++;   /* left hi, left lo, right hi, right lo */
                            q[0] = (a & 0xff000000UL) | ((b >> 8) & 0x00ff0000UL) | ((c >> 16) & 0xff00UL) | (d >> 24);
                            q[1] = ((a << 8) & 0xff000000UL) | (b & 0x00ff0000UL) | ((c >> 8) & 0xff00UL) | ((d >> 16) & 0xffUL);
                            q[2] = ((a << 16) & 0xff000000UL) | ((b << 8) & 0x00ff0000UL) | (c & 0xff00UL) | ((d >> 8) & 0xffUL);
                            q[3] = (a << 24) | ((b << 16) & 0x00ff0000UL) | ((c << 8) & 0xff00UL) | (d & 0xffUL);
                            q += 4;
                        }
                        o = (UBYTE *)q;
                    }
                    for (; k < n; k++) {
                        o[0] = a0[k]; o[1] = a2[k];
                        o[2] = a1[k]; o[3] = a3[k];
                        o += 4;
                    }
                } else {   /* anything else: as Paula would, 0 and 3 left, 1 and 2 right */
                    WORD *o = buf[cur] + fill * 2;
                    for (k = 0; k < n; k++) {
                        LONG l = 0, r = 0;
                        if (h[0]) l += (LONG)(BYTE)h[0]->ioa_Data[head_off[0] + k] * h[0]->ioa_Volume;
                        if (h[3]) l += (LONG)(BYTE)h[3]->ioa_Data[head_off[3] + k] * h[3]->ioa_Volume;
                        if (h[1]) r += (LONG)(BYTE)h[1]->ioa_Data[head_off[1] + k] * h[1]->ioa_Volume;
                        if (h[2]) r += (LONG)(BYTE)h[2]->ioa_Data[head_off[2] + k] * h[2]->ioa_Volume;
                        l <<= 2; r <<= 2;
                        if (l > 32767) l = 32767; else if (l < -32768) l = -32768;
                        if (r > 32767) r = 32767; else if (r < -32768) r = -32768;
                        *o++ = (WORD)l;
                        *o++ = (WORD)r;
                    }
                }
                fill += n;
                moved = 1;
                /* the ones used up go back to the device */
                Forbid();
                for (c = 0; c < 4; c++) {
                    if (!h[c]) continue;
                    if ((struct Node *)h[c] != chan[c].lh_Head) continue;   /* aborted meanwhile */
                    head_off[c] += n;
                    if (head_off[c] >= h[c]->ioa_Length) {
                        Remove(&h[c]->ioa_Request.io_Message.mn_Node);
                        head_off[c] = 0;
                        h[c]->ioa_Request.io_Error = 0;
                        ReplyMsg(&h[c]->ioa_Request.io_Message);
                        played++;
                    }
                }
                Permit();
                if (fill >= BLOCK_FRAMES) break;
            }
        }

        /* send the buffer when it is full; when AHI has nothing else, as soon
           as it holds 1/8 s (the device's own buffers are tiny: sent one by
           one, AHI got a buffer every 26 ms, which cost a lot), or when the
           device has stopped sending */
        if (moved) { stale = 0; quiet = 0; }
        /* the device stopped sending (end of a track, or the DSP stopped):
           end with a quarter of a second of silence. Some AHI drivers (the Z3660's)
           leave the card playing its last buffer round and round once AHI
           has nothing more - that should be silence, not the music */
        if (!moved && !fill && !quiet && ahi_open && !busy[cur] && !busy[cur ^ 1] && stale >= 40) {   /* 1.6 s of nothing: it has really stopped */
            int nfr = (int)((rate ? rate : 44100) / 4);
            if (nfr > BLOCK_FRAMES) nfr = BLOCK_FRAMES;
            memset(buf[cur], 0, (size_t)nfr * 4);
            fill = nfr;
            quiet = 1;
        }
        if (fill && !busy[cur] &&
            (fill >= BLOCK_FRAMES ||
             (!busy[cur ^ 1] && (fill >= (int)((rate ? rate : 44100) / 8) || stale >= 3)))) {
            if (!ahi_open) {
                open->ahir_Version = 4;
                if (OpenDevice((STRPTR)"ahi.device", 0, (struct IORequest *)open, 0) == 0) {
                    ahi_open = 1;
                    for (i = 0; i < NBLK; i++) {
                        req[i] = AllocVec(sizeof(struct P2AAHIRequest), MEMF_PUBLIC);
                        if (req[i]) CopyMem(open, req[i], sizeof(struct P2AAHIRequest));
                    }
                }
            }
            if (ahi_open && req[cur]) {
                struct P2AAHIRequest *r = req[cur];
                r->ahir_Std.io_Command = CMD_WRITE;
                r->ahir_Std.io_Data = buf[cur];
                r->ahir_Std.io_Length = (ULONG)fill * 4;
                r->ahir_Std.io_Offset = 0;
                r->ahir_Type = P2A_AHIST_S16S;
                r->ahir_Frequency = rate ? rate : 44100;
                r->ahir_Volume = 0x10000;
                r->ahir_Position = 0x8000;
                r->ahir_Link = busy[cur ^ 1] ? req[cur ^ 1] : NULL;
                SendIO((struct IORequest *)r);
                busy[cur] = 1;
                n_sent++;
                /* its own length, after the one before it, and 2 s to spare */
                due[cur] = (busy[cur ^ 1] ? due[cur ^ 1] : ticks()) +
                           (ULONG)fill * 50 / (rate ? rate : 44100) + 100;
            }
            fill = 0;
            cur ^= 1;
            idle = 0;
            stale = 0;
        }

        /* nothing for a while: let go of AHI (an MHI driver may want the
           sound hardware) */
        if (!moved && !busy[0] && !busy[1] && ahi_open && ++idle > 100) {
            for (i = 0; i < NBLK; i++) if (req[i]) { FreeVec(req[i]); req[i] = NULL; }
            CloseDevice((struct IORequest *)open);
            ahi_open = 0;
            idle = 0;
        }

        if (!moved) {
            ULONG w = (1UL << mixer_sig) | SIGBREAKF_CTRL_C | (1UL << port->mp_SigBit);
            if (fill && !busy[cur ^ 1]) {
                /* part of a buffer and AHI idle: more is surely coming */
                if (!(SetSignal(0, 0) & w)) Delay(2);
                SetSignal(0, w);
                stale++;
            } else if (ahi_open && !busy[0] && !busy[1]) {
                /* idle with AHI open: look again now and then, to let it go */
                if (!(SetSignal(0, 0) & w)) Delay(2);
                SetSignal(0, w);
                stale++;
            } else if ((busy[0] || busy[1]) && topen) {
                /* AHI replies on the port, the device signals; and a
                   second's timer, for a reply that never comes */
                tr->tr_node.io_Command = TR_ADDREQUEST;
                tr->tr_time.tv_secs = 1;
                tr->tr_time.tv_micro = 0;
                SendIO((struct IORequest *)tr);
                Wait(w | (1UL << tport->mp_SigBit));
                if (!CheckIO((struct IORequest *)tr)) AbortIO((struct IORequest *)tr);
                WaitIO((struct IORequest *)tr);
            } else
                Wait(w);            /* AHI replies on the port, the device signals */
        }
    }

    for (i = 0; i < NBLK; i++)
        if (busy[i]) { AbortIO((struct IORequest *)req[i]); WaitIO((struct IORequest *)req[i]); }
    if (ahi_open) CloseDevice((struct IORequest *)open);
    if (topen) CloseDevice((struct IORequest *)tr);
    if (tr) DeleteIORequest((struct IORequest *)tr);
    if (tport) DeleteMsgPort(tport);
    for (i = 0; i < NBLK; i++) { if (req[i]) FreeVec(req[i]); if (buf[i]) FreeVec(buf[i]); }
    if (open) DeleteIORequest((struct IORequest *)open);
    if (port) DeleteMsgPort(port);
    Forbid();
    mixer = NULL;
    if (mixer_sig >= 0) FreeSignal(mixer_sig);
    mixer_sig = -1;
    mixer_running = 0;
}

/* ---- on and off ------------------------------------------------------ */

int p2a_active(void) { return diverting; }
unsigned long p2a_count(void) { return played; }

void p2a_stats(char *s)
{
    int c, w = 0;
    struct Node *n;
    Forbid();
    for (c = 0; c < 4; c++) for (n = chan[c].lh_Head; n && n->ln_Succ; n = n->ln_Succ) w++;
    Permit();
    /* writes in / given back / waiting; AHI buffers sent / back / lost */
    sprintf(s, "AHI %lu %lu %d  %lu/%lu x%lu", (unsigned long)n_in, (unsigned long)played, w,
            (unsigned long)n_sent, (unsigned long)n_back, (unsigned long)n_lost);
}

static void err_set(char *err, int len, const char *s)
{
    if (err && len > 0) { strncpy(err, s, len - 1); err[len - 1] = 0; }
}

int p2a_enable(int on, char *err, int errlen)
{
    int c;
    if (on == diverting) return 1;
    if (on) {
        struct MsgPort *mp;
        if (!stub_begin) {
            /* the stubs stay behind for good: something may patch on top */
            stub_begin = AllocMem(16, MEMF_PUBLIC | MEMF_CLEAR);
            stub_abort = AllocMem(16, MEMF_PUBLIC | MEMF_CLEAR);
            if (!stub_begin || !stub_abort) { err_set(err, errlen, "no memory"); return 0; }
        }
        if (!open_req) {
            mp = CreateMsgPort();
            open_req = mp ? (struct P2AIOAudio *)CreateIORequest(mp, sizeof(struct P2AIOAudio)) : NULL;
            if (!open_req) { if (mp) DeleteMsgPort(mp); err_set(err, errlen, "no memory"); return 0; }
            open_req->ioa_Length = 0;               /* no channels: just open it */
            if (OpenDevice((STRPTR)"audio.device", 0, (struct IORequest *)open_req, 0) != 0) {
                DeleteIORequest((struct IORequest *)open_req);
                DeleteMsgPort(mp);
                open_req = NULL;
                err_set(err, errlen, "audio.device didn't open");
                return 0;
            }
        }
        if (!audio_dev) {
            audio_dev = open_req->ioa_Request.io_Device;
            for (c = 0; c < 4; c++) {       /* (NewList is amiga.lib's) */
                chan[c].lh_Head = (struct Node *)&chan[c].lh_Tail;
                chan[c].lh_Tail = NULL;
                chan[c].lh_TailPred = (struct Node *)&chan[c].lh_Head;
            }
            Forbid();
            orig_begin = SetFunction((struct Library *)audio_dev, -30, (APTR)stub_begin);
            orig_abort = SetFunction((struct Library *)audio_dev, -36, (APTR)stub_abort);
            set_stub(stub_begin, orig_begin);       /* pass-through until we're ready */
            set_stub(stub_abort, orig_abort);
            Permit();
        }
        mixer_quit = 0;
        mixer_began = 0;
        if (!CreateNewProcTags(NP_Entry, AWT mixer_entry, NP_Name, AWT "AmiWave Paula to AHI",
                               NP_Priority, 21, NP_StackSize, 8192, TAG_DONE)) {
            err_set(err, errlen, "no memory");
            return 0;
        }
        while (!mixer_began) Delay(1);
        if (!mixer || !mixer_running) { err_set(err, errlen, "no memory"); return 0; }
        Forbid();
        active_mask = 0;
        set_stub(stub_begin, (APTR)p2a_beginio);
        set_stub(stub_abort, (APTR)p2a_abortio);
        diverting = 1;
        Permit();
        played = 0;
        return 1;
    }

    /* off: the stubs pass everything on again, waiting writes go back
       (the device takes them as aborted), the mixer ends. The vectors stay
       on the stubs for good (something may have patched on top of them
       since), so audio.device can be closed safely. */
    Forbid();
    diverting = 0;
    set_stub(stub_begin, orig_begin);
    set_stub(stub_abort, orig_abort);
    abort_chans(15);
    active_mask = 0;
    mixer_quit = 1;
    if (mixer) Signal(mixer, SIGBREAKF_CTRL_C);
    Permit();
    while (mixer_running) Delay(1);
    if (open_req) {
        struct MsgPort *mp = open_req->ioa_Request.io_Message.mn_ReplyPort;
        CloseDevice((struct IORequest *)open_req);
        DeleteIORequest((struct IORequest *)open_req);
        DeleteMsgPort(mp);
        open_req = NULL;
    }
    return 1;
}

#else

int p2a_enable(int on, char *err, int errlen)
{
    if (on && err && errlen > 0) { strncpy(err, "only on 68k Amigas", errlen - 1); err[errlen - 1] = 0; }
    return !on;
}
int p2a_active(void) { return 0; }
unsigned long p2a_count(void) { return 0; }
void p2a_stats(char *s) { s[0] = 0; }

#endif
