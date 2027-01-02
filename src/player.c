/*
 * AmiWave - the player process
 *
 * Runs as its own AmigaOS process so decoding never stalls the GUI.
 * Decodes MP3 with libmad (fixed point, no FPU needed) and plays it
 * through ahi.device with two double-buffered CMD_WRITE requests.
 */
#include <exec/types.h>
#include <exec/memory.h>
#include <exec/io.h>
#include <exec/ports.h>
#include <dos/dos.h>
#include <dos/dostags.h>
#include <proto/exec.h>
#include <proto/dos.h>

#include <stdio.h>
#include <devices/timer.h>
#include <proto/timer.h>
#include <string.h>

#include "shared.h"
#include "source.h"
#include "mad.h"
#ifdef AW_SYNTH060
#include "synth060.h"
#endif
#include "ppcdecoder.h"
#include "mhi.h"
#include "zz9k.h"
#include "cardin.h"
#include "dspvis.h"
#include "dspmp3.h"
#if defined(__mc68000__) && !defined(AW_NO_DSP)
#include "dspidle.h"
#endif
#include "mp3spec.h"
#include "paula2ahi.h"
#include "paula.h"
#include "awversion.h"
#include "meter.h"
#include "z3660.h"

/* ---- minimal ahi.device definitions (from AHI's devices/ahi.h) ---- */
#define AHI_DEVNAME      "ahi.device"
#define AHI_DEFAULT_UNIT 0
#define AHIST_S16S       3UL

struct AWAHIRequest {
    struct IOStdReq      ahir_Std;
    UWORD                ahir_Version;
    UWORD                ahir_Pad1;
    ULONG                ahir_Private[2];
    ULONG                ahir_Type;
    ULONG                ahir_Frequency;
    LONG                 ahir_Volume;
    LONG                 ahir_Position;
    struct AWAHIRequest *ahir_Link;
};

/* ---- sizes ---- */
#define AUDIO_FRAMES  16384                   /* the most stereo frames in a buffer (radio streams) */
#define FRAMES_FILE   8192                    /* files: two of these, ~0.37 s queued at 44.1 kHz */
#define FRAMES_NET    16384                   /* radio: two of these, ~0.75 s queued */
#define AUDIO_BYTES   (AUDIO_FRAMES * 4)
/* AHI buffers queued. Two: a request linked to one that is itself still
   waiting can be lost by AHI (the player then waited for it for ever), so
   radio streams get bigger buffers instead of more of them. */
#define NBUF_MAX      2
#define NBUF_FILE     2
#define NBUF_NET      2
#define INBUF_SIZE    16384
#define PREBUFFER     (40 * 1024)             /* ~2.5 s at 128 kbit/s     */

#define CMD_SIGS      (SIGBREAKF_CTRL_C | SIGBREAKF_CTRL_E)

/* E-clock, for the decoding shares in Show timings (main opens timer.device) */
static ULONG pl_eclock_hz = 1;
static ULONG pl_eclock(void)
{
    struct EClockVal ev;
    if (!TimerBase) return 0;
    pl_eclock_hz = ReadEClock(&ev);
    return ev.ev_lo;
}

struct Decoder {
    struct mad_stream stream;
    struct mad_frame  frame;
    struct mad_synth  synth;
#ifdef AW_SYNTH060
    struct AWSynth    syn;          /* used instead of it: 68060 code, straight to 16 bit */
    WORD              pcm[1152 * 2];
#endif
    UBYTE inbuf[INBUF_SIZE + MAD_BUFFER_GUARD];
};

struct Player {
    struct PlayerShared *ps;
    struct MsgPort      *port;
    struct AWAHIRequest *req[NBUF_MAX];
    int                  pending[NBUF_MAX];
    ULONG                frames_in[NBUF_MAX];
    WORD                *buf[NBUF_MAX];
    int                  cur;
    int                  nb;         /* buffers in use (2) */
    int                  retries;    /* radio: reconnections in a row */
    int                  reconnect;  /* this play() is a reconnection */
    ULONG                afr;        /* frames per buffer: FRAMES_FILE, or FRAMES_NET for radio */
    ULONG                play_t0;    /* E-clock when the buffer now playing began */
    ULONG                play_len;   /* its length, in frames (0: none) */
    ULONG                fill;
    ULONG                dsp_ahead;  /* frames the DSP has queued, past fill */
    BOOL                 dsp_direct; /* the DSP writes into buf[] itself */
    int                  dsp_sps;    /* pcm frames per slot from the DSP: 32, or 16 at half the rate */
    BOOL                 dsp_stalled;/* a result didn't come: the DSP stopped answering */
    ULONG                rate;
    ULONG                played;     /* frames played in this track */
    ULONG                played_rate;
    ULONG                back_t;     /* E-clock: when AHI last gave a buffer back */
    BOOL                 ahi_open;
    BOOL                 paula;         /* open: Paula itself, not AHI */
    BOOL                 paula_band;    /* nothing above half the rate's limit is in the sound */
    ULONG                paula_end[NBUF_MAX];
    BOOL                 ahi_susp;      /* device closed for a pause, buffers kept */
    BOOL                 ahi_dead;      /* AHI stopped giving buffers back */
    APTR                 bufmem[NBUF_MAX];  /* unaligned blocks behind buf[] */
    struct PPCDecoder   *ppc;
    BOOL                 ppc_tried;
    char                 ppc_error[128];
    struct Decoder      *dec;
    struct Source        src;
    char                 url[AW_URL];
    int                  next_cmd;
    int                  seek_pm;
    int                  dsp_fails;  /* tracks in a row where the 68k + DSP decoder failed */
    struct Library      *mhi_base;   /* the MHI driver, while open */
    char                 mhi_path[256];
    ULONG                mhi_t0, mhi_t_open;     /* 1/50 s, for ps->mhi_times */
    /* mhimdev's decoder, kept from track to track: a new one costs ~11 s
       (dsp3210mpeg starts the DSP at its first buffer) */
    APTR                 mhi_keep;
    BYTE                 mhi_keep_sig;
    UBYTE               *mhi_keep_bufs[8];
};

static ULONG ticks50(void)
{
    struct DateStamp ds;
    DateStamp(&ds);
    return (ULONG)ds.ds_Days * 4320000UL + (ULONG)ds.ds_Minute * 3000UL + (ULONG)ds.ds_Tick;
}

static void tsec(char *d, ULONG t) { sprintf(d, "%lu.%lu", (unsigned long)(t / 50), (unsigned long)((t % 50) / 5)); }

static struct PlayerShared *g_ps;
static struct Player *g_pl;
static void set_state(struct Player *pl, int state, const char *msg);
static void connect_note(const char *what) { if (g_pl) set_state(g_pl, PS_CONNECTING, what); }

/* ------------------------------------------------------------------ */

void aw_strlcpy(char *dst, const char *src, LONG size)
{
    LONG i;
    if (size <= 0) return;
    for (i = 0; i < size - 1 && src[i]; i++) dst[i] = src[i];
    dst[i] = 0;
}

/* libmad's allocations (see libmad/config.h) */
void *aw_mad_malloc(size_t n)
{
    return AllocVec(n ? n : 1, MEMF_ANY);
}

void *aw_mad_calloc(size_t n, size_t s)
{
    size_t total = n * s;
    return AllocVec(total ? total : 1, MEMF_ANY | MEMF_CLEAR);
}

void aw_mad_free(void *p)
{
    if (p) FreeVec(p);
}

static void notify(struct Player *pl)
{
    Signal(pl->ps->gui_task, pl->ps->gui_sigmask);
}

static void set_state(struct Player *pl, int state, const char *msg)
{
    struct PlayerShared *ps = pl->ps;
    ObtainSemaphore(&ps->lock);
    ps->state = state;
    if (msg) aw_strlcpy(ps->message, msg, AW_STR);
    else ps->message[0] = 0;
    ReleaseSemaphore(&ps->lock);
    notify(pl);
    if (state == PS_ERROR && ps->is_stream && msg) aw_log_line(msg);
}

/* Take a pending command, if any. Returns PC_NONE when there is none. */
static int take_cmd(struct Player *pl)
{
    struct PlayerShared *ps = pl->ps;
    int c;
    SetSignal(0, SIGBREAKF_CTRL_E);
    ObtainSemaphore(&ps->lock);
    c = ps->cmd;
    if (c == PC_PLAY) aw_strlcpy(pl->url, ps->cmd_url, AW_URL);
    if (c == PC_SEEK) pl->seek_pm = ps->cmd_seek;
    ps->cmd = PC_NONE;
    ReleaseSemaphore(&ps->lock);
    if (SetSignal(0, 0) & SIGBREAKF_CTRL_C) {
        SetSignal(0, SIGBREAKF_CTRL_C);
        c = PC_QUIT;
    }
    return c;
}

volatile const char *aw_player_where;
volatile ULONG aw_player_beat;

/* T:AmiWave.log: what went wrong with the sound output, and when */
void aw_log_line(const char *what)
{
    BPTR f = Open((STRPTR)"T:AmiWave.log", MODE_READWRITE);
    struct DateStamp ds;
    char line[300];
    DateStamp(&ds);
    sprintf(line, "%02ld:%02ld:%02ld.%02ld  %lu s into the track: %.220s\n",
            (long)(ds.ds_Minute / 60), (long)(ds.ds_Minute % 60), (long)(ds.ds_Tick / 50), (long)(ds.ds_Tick % 50 * 2),
            (unsigned long)(g_ps ? g_ps->elapsed : 0), what);
    aw_logwin_put(line);
    if (!f) return;
#ifdef __amigaos4__
    ChangeFilePosition(f, 0, OFFSET_END);
#else
    Seek(f, 0, OFFSET_END);
#endif
    Write(f, line, (LONG)strlen(line));
    Close(f);
}

static void aw_log(const char *what, struct Player *pl) { (void)pl; aw_log_line(what); }

/* ---- a crash in the player (68k) ------------------------------------
   The player process's trap handler: instead of the Software Failure
   requester, what crashed and where goes into T:AmiWave.log (the program
   counter as an offset that the build's link map turns into a function,
   the registers, the stack), the DSP is let go and the player stops. */
#if defined(__mc68000__) && !defined(__AROS__) && !defined(__MORPHOS__)
ULONG aw_crash_regs[16];            /* d0-d7, a0-a6, usp */
ULONG aw_crash_trap, aw_crash_pc, aw_crash_ea;
UWORD aw_crash_sr, aw_crash_fmt;
ULONG aw_crash_stack[1024];         /* the stack the report runs on */
static volatile const char *crash_where;
static struct PlayerShared *crash_ps;
void aw_crash_land(void);
void aw_trap(void);

/* supervisor mode: (sp) the trap number, then the exception frame (SR, PC,
   format/vector; formats 2, 3 and 4 have an address at 8). Back to user
   mode in aw_crash_land, on a stack of its own */
__asm__(
    "   .text\n"
    "   .even\n"
    "   .globl _aw_trap\n"
    "_aw_trap:\n"
    "   movem.l %d0-%d7/%a0-%a6,_aw_crash_regs\n"
    "   move.l  %usp,%a0\n"
    "   move.l  %a0,_aw_crash_regs+60\n"
    "   move.l  (%sp)+,_aw_crash_trap\n"
    "   move.w  (%sp),_aw_crash_sr\n"
    "   move.l  2(%sp),_aw_crash_pc\n"
    "   move.w  6(%sp),_aw_crash_fmt\n"
    "   move.l  8(%sp),_aw_crash_ea\n"
    "   lea     _aw_crash_stack+4000,%a0\n"
    "   move.l  %a0,%usp\n"
    "   move.l  #_aw_crash_land,2(%sp)\n"
    "   andi.w  #0xd8ff,(%sp)\n"        /* user mode, interrupts on, no trace */
    "   rte\n");

static void crash_line(BPTR f, const char *s) { Write(f, (APTR)s, (LONG)strlen(s)); aw_logwin_put(s); }

void aw_crash_land(void)
{
    BPTR f;
    char line[200];
    int i;
    ULONG base = (ULONG)&aw_crash_land;
    f = Open((STRPTR)"T:AmiWave.log", MODE_READWRITE);
    if (f) {
        const char *what = aw_crash_trap == 2 ? "bus error" : aw_crash_trap == 3 ? "address error" :
                           aw_crash_trap == 4 ? "illegal instruction" : aw_crash_trap == 5 ? "divide by zero" :
                           aw_crash_trap == 8 ? "privilege violation" : aw_crash_trap == 10 ? "line A" :
                           aw_crash_trap == 11 ? "line F" : "trap";
        Seek(f, 0, OFFSET_END);
        sprintf(line, "\n*** AmiWave Player crashed: %s (trap %lu), %s\n", what, (unsigned long)aw_crash_trap,
                "AmiWave " AW_VERSION " " AW_DATE AW_BUILD);
        crash_line(f, line);
        sprintf(line, "PC %08lx = aw_crash_land %+ld   SR %04x  frame %04x  address %08lx\n",
                (unsigned long)aw_crash_pc, (long)(aw_crash_pc - base), aw_crash_sr, aw_crash_fmt,
                (unsigned long)aw_crash_ea);
        crash_line(f, line);
        sprintf(line, "decoder: %s   doing: %s\n", crash_ps ? crash_ps->decoder : "?",
                crash_where ? (const char *)crash_where : "-");
        crash_line(f, line);
        for (i = 0; i < 16; i += 4) {
            static const char *const nm[4] = { "D0", "D4", "A0", "A4" };
            sprintf(line, "%s  %08lx %08lx %08lx %08lx\n", nm[i / 4], (unsigned long)aw_crash_regs[i],
                    (unsigned long)aw_crash_regs[i + 1], (unsigned long)aw_crash_regs[i + 2], (unsigned long)aw_crash_regs[i + 3]);
            crash_line(f, line);
        }
        if (aw_crash_pc >= 0x200 && !(aw_crash_pc & 1)) {
            UWORD *c = (UWORD *)aw_crash_pc;
            sprintf(line, "code at PC: %04x %04x %04x %04x\n", c[0], c[1], c[2], c[3]);
            crash_line(f, line);
        }
        /* the stack: code addresses in it (as offsets) are where it came from */
        {
            ULONG *sp = (ULONG *)aw_crash_regs[15];
            if (!((ULONG)sp & 1) && (ULONG)sp >= 0x1000) {
                crash_line(f, "stack (calls as aw_crash_land +/- offset):\n");
                for (i = 0; i < 48; i++) {
                    ULONG v = sp[i];
                    long off = (long)(v - base);
                    if (off > -1500000L && off < 1500000L && !(v & 1))
                        sprintf(line, "  sp+%03d  %08lx  (%+ld)\n", i * 4, (unsigned long)v, off);
                    else
                        sprintf(line, "  sp+%03d  %08lx\n", i * 4, (unsigned long)v);
                    crash_line(f, line);
                }
            }
        }
        Close(f);
    }
#if !defined(AW_NO_DSP)
    dspmp3_abandon();
    dspmp3_close();                 /* the DSP free for DSPTest and the rest */
#endif
    paula_close();                  /* quiet, and its interrupt taken out */
    if (crash_ps) {
        ObtainSemaphore(&crash_ps->lock);
        aw_strlcpy(crash_ps->message, "The player crashed: details in T:AmiWave.log", AW_STR);
        crash_ps->state = PS_ERROR;
        ReleaseSemaphore(&crash_ps->lock);
        if (crash_ps->gui_task) Signal(crash_ps->gui_task, crash_ps->gui_sigmask);
    }
    Wait(0);                        /* as the Suspend button would */
}

static void crash_catch(struct PlayerShared *ps)
{
    struct Task *t = FindTask(NULL);
    crash_ps = ps;
    t->tc_TrapCode = (APTR)aw_trap;
}
#define CRASH_WHERE(s) (crash_where = (s))
#else
#define crash_catch(ps) ((void)0)
#define CRASH_WHERE(s) ((void)0)
#endif

/* ---- AHI ----------------------------------------------------------- */

/* the sound goes through AHI, or straight to Paula (paula.c): the same
   buffers, and the same "has it been played" */
static BOOL out_done(struct Player *pl, int i)
{
    return pl->paula ? paula_done(pl->paula_end[i]) : CheckIO((struct IORequest *)pl->req[i]) != NULL;
}

static BOOL paula_wanted(struct Player *pl)
{
    struct PlayerShared *ps = pl->ps;
    char err[40];
    if (!ps->paula) { ps->paula_note[0] = 0; return FALSE; }
    if (paula_open(err, sizeof(err))) { ps->paula_note[0] = 0; return TRUE; }
    if (!ps->paula_note[0]) {
        char l[100];
        sprintf(l, "Paula: %s; through AHI", err);
        aw_strlcpy(ps->paula_note, l, sizeof(ps->paula_note));
        aw_log(l, pl);
    }
    return FALSE;
}

static BOOL ahi_open(struct Player *pl)
{
    int i;
    pl->paula = paula_wanted(pl);
    if (pl->paula) goto buffers;
    pl->port = CreateMsgPort();
    if (!pl->port) return FALSE;
    pl->req[0] = (struct AWAHIRequest *)CreateIORequest(pl->port, sizeof(struct AWAHIRequest));
    if (!pl->req[0]) return FALSE;
    pl->req[0]->ahir_Version = 4;
    if (OpenDevice((STRPTR)AHI_DEVNAME, AHI_DEFAULT_UNIT, (struct IORequest *)pl->req[0], 0) != 0) {
        DeleteIORequest((struct IORequest *)pl->req[0]);
        pl->req[0] = NULL;
        return FALSE;
    }
    for (i = 1; i < NBUF_MAX; i++) {
        pl->req[i] = AllocVec(sizeof(struct AWAHIRequest), MEMF_PUBLIC);
        if (!pl->req[i]) return FALSE;
        CopyMem(pl->req[0], pl->req[i], sizeof(struct AWAHIRequest));
    }
buffers:
    /* 32-byte aligned so a PowerPC decoder can write into them safely */
    for (i = 0; i < NBUF_MAX; i++) {
        pl->bufmem[i] = AllocVec(AUDIO_BYTES + 64, MEMF_PUBLIC);
        if (!pl->bufmem[i]) return FALSE;
        pl->buf[i] = (WORD *)(((aw_uptr)pl->bufmem[i] + 31) & ~(aw_uptr)31);
    }
    if (pl->nb < 2) pl->nb = NBUF_FILE;
    if (!pl->afr) pl->afr = FRAMES_FILE;
    pl->ahi_open = TRUE;
    pl->ahi_dead = FALSE;
    return TRUE;
}

static void ahi_close(struct Player *pl)
{
    int i;
    if (pl->paula) paula_close();
    else if (pl->ahi_open) CloseDevice((struct IORequest *)pl->req[0]);
    pl->paula = FALSE;
    pl->ps->paula_hz = 0;
    for (i = 1; i < NBUF_MAX; i++) if (pl->req[i]) FreeVec(pl->req[i]);
    if (pl->req[0]) DeleteIORequest((struct IORequest *)pl->req[0]);
    for (i = 0; i < NBUF_MAX; i++) {
        if (pl->bufmem[i]) FreeVec(pl->bufmem[i]);
        pl->req[i] = NULL;
        pl->bufmem[i] = NULL;
        pl->buf[i] = NULL;
        pl->pending[i] = 0;
    }
    if (pl->port) DeleteMsgPort(pl->port);
    pl->port = NULL;
    pl->ahi_open = FALSE;
    pl->ahi_susp = FALSE;
}

/* A long pause: close the device (so the card's AHI driver stops working
   too) but keep the buffers and what is in them */
static void ahi_suspend(struct Player *pl)
{
    int i;
    if (!pl->ahi_open) return;
    for (i = 0; i < NBUF_MAX; i++) if (pl->pending[i]) return;
    if (pl->paula) paula_close();
    else CloseDevice((struct IORequest *)pl->req[0]);
    pl->ahi_open = FALSE;
    pl->ahi_susp = TRUE;
}

static BOOL ahi_resume(struct Player *pl)
{
    if (!pl->ahi_susp) return pl->ahi_open;
    if (pl->paula) {
        if (!paula_open(NULL, 0)) return FALSE;
        pl->ahi_susp = FALSE;
        pl->ahi_open = TRUE;
        return TRUE;
    }
    pl->req[0]->ahir_Version = 4;
    if (OpenDevice((STRPTR)AHI_DEVNAME, AHI_DEFAULT_UNIT, (struct IORequest *)pl->req[0], 0) != 0) return FALSE;
    {
        int i;
        for (i = 1; i < NBUF_MAX; i++) CopyMem(pl->req[0], pl->req[i], sizeof(struct AWAHIRequest));
    }
    pl->ahi_susp = FALSE;
    pl->ahi_open = TRUE;
    return TRUE;
}

static void ahi_stop(struct Player *pl);

/* AHI open for software decoding; a failed attempt leaves nothing behind */
static BOOL ahi_ensure(struct Player *pl)
{
    /* the other one is wanted now (Settings / Sound straight to Paula) */
    if ((pl->ahi_open || pl->ahi_susp) && !pl->paula != !pl->ps->paula &&
        (pl->paula || paula_wanted(pl))) {
        BOOL was = pl->paula;
        ahi_stop(pl);
        ahi_close(pl);
        if (!was) paula_close();        /* (only tried; ahi_open() opens it) */
    }
    if (pl->ahi_susp && ahi_resume(pl)) return TRUE;
    if (pl->ahi_open) return TRUE;
    if (ahi_open(pl)) return TRUE;
    ahi_close(pl);
    return FALSE;
}

/* publish the buffer that is now audible for the visualiser */
static void publish_vis(struct Player *pl, int idx)
{
    struct PlayerShared *ps = pl->ps;
    ULONG frames = pl->frames_in[idx], i;
    WORD *b = pl->buf[idx];
    int w = ps->vis_idx ^ 1;
    WORD *o = ps->vis[w];
    if (frames > VIS_BUF) frames = VIS_BUF;
    for (i = 0; i < frames; i++)
        o[i] = (WORD)(((LONG)b[i * 2] + (LONG)b[i * 2 + 1]) >> 1);
    ps->vis_frames[w] = frames;
    ps->vis_idx = w;
    ps->vis_t0 = pl_eclock();
    ps->vis_seq++;
}

/* AHI stopped giving a buffer back: let go of it as it is (its requests
   and buffers are left behind, as the driver may still have them) and open
   it afresh for the next track */
static void ahi_lost(struct Player *pl)
{
    int i;
    if (pl->paula) { paula_close(); pl->paula = FALSE; }
    for (i = 0; i < NBUF_MAX; i++) {
        pl->req[i] = NULL;
        pl->bufmem[i] = NULL;       /* (buf[] stays: written to harmlessly until the loop stops) */
        pl->pending[i] = 0;
    }
    pl->port = NULL;
    pl->ahi_open = FALSE;
    pl->ahi_susp = FALSE;
    pl->ahi_dead = TRUE;
    pl->fill = 0;
    pl->play_len = 0;
}


#ifdef Z_INT_STATUS
/* A Z3660's sound (and network) can stop because its interrupt has got
   stuck: its firmware raises INT6 only when no interrupt was waiting before,
   and when its sound interrupt comes just as the line is being dropped for
   the last one, the new one is noted but the line stays down. From then on
   something is always waiting, so the line never goes up again: the AHI
   driver isn't called any more and gives no buffers back (firmware 1.03
   beta 21, interrupt.c). Taking those back, as the drivers do after each
   interrupt, makes the next one raise the line again. Sound
   comes 50 times a second, and the network asks again. */
static volatile UBYTE *z3660_regs(void)
{
    static volatile UBYTE *regs;
    static BYTE looked;
    if (!looked) { regs = z3660_find(); looked = 1; }
    return regs;
}

static void z3660_take_back(volatile UBYTE *regs, ULONG stuck, struct Player *pl)
{
    char line[120];
    sprintf(line, "Z3660: interrupts stuck: %s%s%s%s", stuck & 2 ? "sound " : "", stuck & 1 ? "network " : "",
            stuck & 4 ? "USB " : "", stuck ? "- taking them back" : "none");
    if (stuck) *(volatile ULONG *)(regs + Z_CONFIG) = 8 | stuck << 4;
    {   /* should it happen all the time: a line every 2 seconds is enough */
        static ULONG last;
        ULONG now = pl_eclock();
        if (last && now - last < 2 * pl_eclock_hz) return;
        last = now | 1;
    }
    aw_log(line, pl);
}

/* The drivers take the sound's and the network's interrupts back at once,
   before any program gets to run: one still there after 80 ms, each time we
   looked, is stuck. */
struct Z3660Watch { ULONG since; UBYTE seen, bits; };

static int z3660_look(struct Z3660Watch *w, ULONG mask)
{
    volatile UBYTE *regs = z3660_regs();
    ULONG st, now;
    if (!regs) return 0;
    st = *(volatile ULONG *)(regs + Z_INT_STATUS) & 7;
    if (!w->seen) w->bits = mask;
    w->bits &= st;
    if (!w->bits) { w->seen = 0; return 0; }
    now = pl_eclock();
    if (!w->seen) { w->seen = 1; w->since = now; return 0; }
    if (w->seen < 4) w->seen++;
    if (w->seen < 4 || now - w->since < pl_eclock_hz / 1000 * 80) return 0;
    w->seen = 0;
    z3660_take_back(regs, st, NULL);    /* the line is down: whatever waits now is stuck too */
    return 1;
}

/* the player: for every frame and every tick of waiting, so before the sound
   has stopped for long */
static void z3660_check(struct Player *pl)
{
    static struct Z3660Watch w;
    if (z3660_look(&w, 2)) pl->ps->ahi_restarts++;
}

/* The card's network can stand still with nothing stuck in its interrupts. It
   keeps received packets in a row and numbers them; its driver leaves a
   packet with the number of the last one it had, taking it for that one, and
   waits. When the row is empty, the firmware starts at its first place again
   and writes the last number there - but a packet that arrives just then is
   there already, and gets that number. The driver never takes it, so never
   asks for the next, until 64 more have arrived and the firmware throws them
   all away: seconds, or for ever when everyone waits for an answer
   (ethernet_receive_frame in ethernet.c, firmware 1.03 beta 21 and 22).
   So when the player waits and nothing at all has moved there for a while,
   say "done with this packet" in the driver's place. With no packet waiting
   that does nothing; else that one is lost and sent again by TCP. */
static void z3660_net_watch(void)
{
    static ULONG rx, addr, since;
    static UWORD num;
    static int still, nudges;
    volatile UBYTE *regs = z3660_regs();
    ULONG a, now;
    UWORD n = 0;
    char l[120];
    if (!regs) return;
    if (!aw_net_want || aw_net_rx != rx) {
        if (nudges >= 2 && aw_net_rx != rx) {
            sprintf(l, "Z3660: the network goes on after %lu ms (nudged %d times)",
                    (unsigned long)((pl_eclock() - since) / (pl_eclock_hz / 1000 ? pl_eclock_hz / 1000 : 1)), nudges);
            aw_log_line(l);
        }
        if (aw_net_rx != rx) nudges = 0;
        rx = aw_net_rx;
        still = 0;
        return;
    }
    now = pl_eclock();
    if (!still && !nudges) since = now;
    a = *(volatile ULONG *)(regs + Z_ETH_RX_ADDR);
    if (a < 0x08000000UL) {
        CacheClearE((APTR)(regs + a), 4, CACRF_ClearD);
        n = *(volatile UWORD *)(regs + a + 2);
    }
    if (a != addr || n != num) { addr = a; num = n; still = 1; return; }
    if (++still < 20) return;           /* 0.8 s, each time */
    still = 1;
    *(volatile ULONG *)(regs + Z_ETH_RX) = 1;
    if (++nudges == 2) aw_log_line("Z3660: nothing comes from the network: nudging the card");
}

/* the window, 25 times a second: also while the player waits for the network
   or a server's address, which then never comes, as the network's interrupts
   stop with the sound's */
void player_watch_card(struct PlayerShared *ps)
{
    static struct Z3660Watch w;
    if (z3660_look(&w, ps->decoder_pref == DEC_MHI ? 1 : 3)) ps->ahi_restarts++;
    z3660_net_watch();
}

/* AHI has given nothing back for too long all the same.
   TRUE: that was it, req idx has come back. */
static BOOL z3660_wake(struct Player *pl, int idx)
{
    volatile UBYTE *regs = z3660_regs();
    int i, k;
    if (!regs || pl->paula) return FALSE;
    for (k = 0; k < 3; k++) {           /* (again if another one came in just then) */
        ULONG stuck = 7;
        for (i = 0; i < 5; i++) {       /* normally each is taken back at once */
            stuck &= *(volatile ULONG *)(regs + Z_INT_STATUS);
            Delay(1);
        }
        z3660_take_back(regs, stuck, pl);
        for (i = 0; i < 50; i++) {
            if (out_done(pl, idx)) { aw_log("the Z3660's sound goes on", pl); return TRUE; }
            Delay(1);
        }
        if (!stuck) break;
    }
    aw_log("that didn't help", pl);
    return FALSE;
}
#else
void player_watch_card(struct PlayerShared *ps) { (void)ps; }
#endif

/* AHI stopped answering: abort what is queued and close and open the
   device again. If the driver won't even give the requests back, leave
   them to it and open a new set; if that fails too, the track stops. */
static void ahi_restart(struct Player *pl)
{
    int i, stuck = 0;
    for (i = NBUF_MAX - 1; i >= 0; i--) {
        if (pl->pending[i]) {
            int n;
            if (pl->paula) paula_flush();
            else AbortIO((struct IORequest *)pl->req[i]);
            for (n = 0; n < 50 && !out_done(pl, i); n++) Delay(1);
            if (!out_done(pl, i)) { stuck = 1; break; }
            if (!pl->paula) WaitIO((struct IORequest *)pl->req[i]);
            pl->pending[i] = 0;
        }
    }
    pl->fill = 0;
    pl->cur = 0;
    pl->play_len = 0;
    pl->ps->ahi_restarts++;
    if (pl->paula) {                /* (its buffers are back: that can't fail) */
        aw_log("Paula stopped: playing on", pl);
        return;
    }
#ifdef Z_INT_STATUS
    /* not closed with a Z3660: its AHI driver waits without a limit for its
       own process there, and AmiWave hung with it. The track stops instead */
    if (z3660_regs()) {
        aw_log("the sound driver has stopped; the track stops (AHI left as it is)", pl);
        ahi_lost(pl);
        return;
    }
#endif
    if (!stuck) {
        aw_log("all buffers back; closing AHI", pl);
        CloseDevice((struct IORequest *)pl->req[0]);
        pl->ahi_open = FALSE;
        pl->ahi_susp = TRUE;
        Delay(10);
        aw_log("opening AHI again", pl);
        if (ahi_resume(pl)) { aw_log("AHI open again: playing on", pl); return; }
        aw_log("AHI wouldn't open again", pl);
        pl->ahi_susp = FALSE;
        ahi_lost(pl);
        return;
    }
    aw_log("the driver kept the buffers; leaving them to it and opening a new set", pl);
    ahi_lost(pl);
    if (ahi_open(pl)) { aw_log("AHI open again: playing on", pl); return; }
    aw_log("AHI wouldn't open again: the track stops", pl);
    pl->ahi_open = FALSE;
    pl->ahi_dead = TRUE;
}

static void ahi_wait(struct Player *pl, int idx)
{
    if (pl->pending[idx]) {
        /* not for ever: as long as what is queued takes to play, and 3 s more */
        if (!out_done(pl, idx)) {
            ULONG frames = 0, rate = pl->played_rate ? pl->played_rate : 44100, ticks, n = 0;
            int k;
            for (k = 0; k < NBUF_MAX; k++) if (pl->pending[k]) frames += pl->frames_in[k];
            ticks = frames / (rate / 50 ? rate / 50 : 1) + 50;
            aw_player_where = "AHI: waiting for a buffer to play";
            while (!out_done(pl, idx) && n++ < ticks) {
#ifdef Z_INT_STATUS
                z3660_check(pl);
#endif
                Delay(1);
            }
            if (!out_done(pl, idx)) {
                /* The driver has stopped (its card goes on playing the last
                   bit of sound over and over). Take everything back and
                   open AHI afresh: that starts the driver again. */
                aw_player_where = "AHI: stopped answering";
                aw_log("AHI stopped giving buffers back", pl);
#ifdef Z_INT_STATUS
                if (z3660_wake(pl, idx)) pl->ps->ahi_restarts++;
                else
#endif
                {
                    ahi_restart(pl);
                    aw_player_where = NULL;
                    return;
                }
            }
            aw_player_where = NULL;
        }
        if (!pl->paula) WaitIO((struct IORequest *)pl->req[idx]);
        pl->pending[idx] = 0;
        pl->back_t = pl_eclock();
        pl->played += pl->frames_in[idx];
        if (pl->played_rate) {
            ULONG secs = pl->played / pl->played_rate;
            if (secs != pl->ps->elapsed) {
                pl->ps->elapsed = secs;
                pl->ps->elapsed_ms = secs * 1000 + (pl->played % pl->played_rate) * 1000 / pl->played_rate;
                notify(pl);
            }
        }
    }
}

/* gaps in the sound while the DSP does the IMDCT too, with data at hand:
   4 within 10 s (after the first 3 s) and it goes back to the synthesis only */
static int mhi_fail;             /* run_mhi gave up: 1 at the start, 2 mid-track (the DSP kept stopping) */
static UBYTE xr_gaps;
static ULONG xr_gap_t, xr_calm_t;     /* gaps don't count until xr_calm_t */
extern int (*volatile aw_l3_xr_out)(unsigned int gr, unsigned int ch, mad_fixed_t const xr[576],
                                    unsigned int bt_lo, unsigned int bt_hi,
                                    unsigned int alias, unsigned int sblimit);

static void ahi_send(struct Player *pl)
{
    int c = pl->cur, o = (c + pl->nb - 1) % pl->nb, k;   /* o: the one queued before */
    struct AWAHIRequest *r = pl->req[c];
    if (pl->ahi_dead || (!r && !pl->paula)) { pl->fill = 0; return; }      /* AHI stopped answering */
    if (pl->fill == 0) return;

#if !defined(AW_NO_DSP) && defined(__mc68000__)
    /* the DSP wrote part of it behind the caches' back */
    if (pl->dsp_direct) CacheClearE(pl->buf[c], pl->fill * 4, CACRF_ClearD);
#endif
    if (pl->paula) goto check_gap;
    r->ahir_Std.io_Message.mn_Node.ln_Pri = 0;
    r->ahir_Std.io_Command = CMD_WRITE;
    r->ahir_Std.io_Data = pl->buf[c];
    r->ahir_Std.io_Length = pl->fill * 4;
    r->ahir_Std.io_Offset = 0;
    r->ahir_Frequency = pl->rate;
    r->ahir_Type = AHIST_S16S;
    r->ahir_Volume = (LONG)pl->ps->volume << 10;     /* 64 -> 0x10000 */
    r->ahir_Position = 0x8000;
    r->ahir_Link = pl->pending[o] ? pl->req[o] : NULL;
check_gap:
    /* the one before already finished: the sound had a gap */
    if (pl->pending[o] && out_done(pl, o)) {
        pl->ps->ahi_dry++;
        if (aw_l3_xr_out && (!pl->src.is_net || src_buffered(&pl->src) >= 32768)) {
            ULONG now = pl_eclock();
            if ((LONG)(now - xr_calm_t) >= 0) {         /* not starting, nor just after a seek */
                if (now - xr_gap_t > 10 * pl_eclock_hz) { xr_gaps = 0; xr_gap_t = now; }
                if (xr_gaps < 255) xr_gaps++;
            }
        }
    }
    if (pl->paula) {
        pl->paula_end[c] = paula_send(pl->buf[c], pl->fill, pl->rate, pl->ps->volume, pl->paula_band);
        pl->ps->paula_hz = paula_rate();
    } else
        SendIO((struct IORequest *)r);
    pl->pending[c] = 1;
    pl->frames_in[c] = pl->fill;
    pl->played_rate = pl->rate;

    pl->cur = (c + 1) % pl->nb;
    pl->fill = 0;
    /* a radio stream: take in what has arrived before waiting */
    src_pump(&pl->src);
    if (pl->src.is_net) pl->ps->net_kb = src_buffered(&pl->src) / 1024;
    /* the next one to fill is the oldest in the queue: wait until it has played */
    ahi_wait(pl, pl->cur);
    if (pl->ahi_dead) return;
#if !defined(AW_NO_DSP) && defined(__mc68000__)
    /* the next one to fill: out of the caches before the DSP writes to it */
    if (pl->dsp_direct) CacheClearE(pl->buf[pl->cur], AUDIO_BYTES, CACRF_ClearD);
#endif
    /* the visualiser shows the one playing now: the oldest still queued */
    pl->play_len = 0;
    for (k = 1; k <= pl->nb; k++) {
        int i = (pl->cur + k) % pl->nb;
        if (pl->pending[i]) {
            publish_vis(pl, i);
            pl->play_t0 = pl_eclock();
            pl->play_len = pl->frames_in[i];
            break;
        }
    }
}

/* Decoding a whole buffer in one go keeps the 68k from the window for that
   long (a third of a second's music on radio): the visualiser froze for a
   moment now and then. So when the buffer being filled is well ahead of the
   one playing - on course to be full by 60% of the way through it - the
   player rests a tick and lets the window draw. */
static void ahi_pace(struct Player *pl)
{
    ULONG rate = pl->ps->samplerate, el, period, target;
    if (!pl->play_len || !rate || pl->fill == 0) return;
    period = (ULONG)((unsigned long long)pl->play_len * pl_eclock_hz / rate);
    el = pl_eclock() - pl->play_t0;
    if (!period || el >= period) return;
    target = (ULONG)((unsigned long long)pl->afr * el * 10 / (period * 6));
    if (pl->fill > target + 1152) Delay(1);
}

static void ahi_stop(struct Player *pl)
{
    int i;
    /* newest first, so none starts as an older one is taken away */
    for (i = NBUF_MAX - 1; i >= 0; i--) {
        if (pl->pending[i]) {
            int n;
            if (pl->paula) paula_flush();
            else AbortIO((struct IORequest *)pl->req[i]);
            for (n = 0; n < 50 && !out_done(pl, i); n++) Delay(1);
            if (!out_done(pl, i)) {     /* AHI stuck */
                aw_log("stopping: AHI didn't give its buffers back within a second", pl);
#ifdef Z_INT_STATUS
                if (!z3660_wake(pl, i))
#endif
                { ahi_lost(pl); return; }
            }
            if (!pl->paula) WaitIO((struct IORequest *)pl->req[i]);
            pl->pending[i] = 0;
        }
    }
    pl->fill = 0;
    pl->cur = 0;
    pl->play_len = 0;
#if !defined(AW_NO_DSP) && defined(__mc68000__)
    if (pl->dsp_direct)
        for (i = 0; i < NBUF_MAX; i++) CacheClearE(pl->buf[i], AUDIO_BYTES, CACRF_ClearD);
#endif
}

static void ahi_drain(struct Player *pl)
{
    int i;
    ahi_send(pl);
    /* oldest first */
    for (i = 0; i < pl->nb; i++) ahi_wait(pl, (pl->cur + i) % pl->nb);
}

/* ---- decoding ------------------------------------------------------- */

static inline WORD scale(mad_fixed_t s)
{
    s += (1L << (MAD_F_FRACBITS - 16));
    if (s >= MAD_F_ONE) s = MAD_F_ONE - 1;
    else if (s < -MAD_F_ONE) s = -MAD_F_ONE;
    return (WORD)(s >> (MAD_F_FRACBITS + 1 - 16));
}

static void update_info(struct Player *pl)
{
    struct PlayerShared *ps = pl->ps;
    if (!pl->src.info_changed) return;
    pl->src.info_changed = 0;
    ObtainSemaphore(&ps->lock);
    if (pl->src.title[0]) aw_strlcpy(ps->title, pl->src.title, AW_STR);
    aw_strlcpy(ps->artist, pl->src.artist, AW_STR);
    if (pl->src.title[0]) aw_strlcpy(ps->title_w, pl->src.title_w, AW_STR);
    aw_strlcpy(ps->artist_w, pl->src.artist_w, AW_STR);
    if (pl->src.bitrate) ps->bitrate = pl->src.bitrate;
    ReleaseSemaphore(&ps->lock);
    notify(pl);
}

/* Handles a command that arrived while playing. Returns 0 to go on
   playing, or a command for the main loop (PC_STOP ends the track). */
static int handle_cmd_playing(struct Player *pl, int c)
{
    if (c == PC_NONE || c == PC_RESUME) return 0;
    if (c != PC_PAUSE) return c;

    /* paused: let AHI finish what it has, then sleep */
    {
        int i;
        for (i = 0; i < pl->nb; i++) ahi_wait(pl, (pl->cur + i) % pl->nb);
    }
    set_state(pl, PS_PAUSED, NULL);
    {   /* paused for more than 2 seconds: let go of AHI (its driver goes
           quiet too); it opens again on resume */
        int t;
        for (t = 0; t < 20 && !(SetSignal(0, 0) & CMD_SIGS); t++) Delay(5);
        if (!(SetSignal(0, 0) & CMD_SIGS)) ahi_suspend(pl);
    }
    for (;;) {
        Wait(CMD_SIGS);
        c = take_cmd(pl);
        if (c == PC_RESUME) {
            if (!ahi_resume(pl)) {
                set_state(pl, PS_ERROR, "AHI didn't open again after the pause");
                return PC_STOP;
            }
            set_state(pl, PS_PLAYING, NULL);
            return 0;
        }
        if (c != PC_NONE && c != PC_PAUSE) {
            ahi_resume(pl);         /* whatever comes next finds AHI as it was */
            return c;
        }
    }
}

/* the clock after a jump to ms */
static void seek_done(struct Player *pl, ULONG ms)
{
    struct PlayerShared *ps = pl->ps;
    pl->played = (ULONG)((unsigned long long)ms * (pl->rate ? pl->rate : 44100) / 1000);
    ObtainSemaphore(&ps->lock);
    ps->elapsed = ms / 1000;
    ps->elapsed_ms = ms;
    if (ps->state == PS_PAUSED) ps->state = PS_PLAYING;
    ReleaseSemaphore(&ps->lock);
    notify(pl);
}

/* Jumps to pl->seek_pm in a local file. Audio already queued is dropped;
   the caller resets its decoder. Returns 1 if the file moved. */
static int do_seek(struct Player *pl)
{
    if (pl->src.is_net || !pl->src.seekable) return 0;
    ahi_stop(pl);
    if (src_seek(&pl->src, pl->seek_pm) != 0) return 0;
    seek_done(pl, (ULONG)((unsigned long long)pl->src.mi.duration_ms * pl->seek_pm / 1000));
    return 1;
}

/* ---- the ZZ9000: decoded on the card's ARM, played through AHI --------- */

#define ZZ_PCM    (128UL * 1024)     /* decoded PCM, read back over Zorro   */
#define ZZ_INPUT  (64UL * 1024)      /* the card's own compressed ring      */
#define ZZ_INPUT_FLAC (256UL * 1024) /* it must hold a whole FLAC frame     */

struct ZZDec {
    ZZ9KShared stage, pcm, input;
    ULONG session;                  /* 0: none */
    ZZ9KStreamResult r;             /* of the last call that worked */
    ULONG seen, off, ack;           /* PCM bytes taken, ring offset, not acknowledged yet */
    ULONG fed;
    ULONG width;                    /* bytes per sample */
};

static BOOL zz_open(char *why)
{
    if (ZZ9KBase) return TRUE;
    ZZ9KBase = OpenLibrary((STRPTR)"zz9k.library", 0);
    if (!ZZ9KBase) { aw_strlcpy(why, "no zz9k.library (ZZ9000 drivers)", 64); return FALSE; }
    if (ZZ9KBase->lib_Revision < ZZ9K_REV_STREAM) {
        CloseLibrary(ZZ9KBase);
        ZZ9KBase = NULL;
        aw_strlcpy(why, "zz9k.library too old - update the ZZ9000 drivers", 64);
        return FALSE;
    }
    return TRUE;
}

static void zz_free(ZZ9KShared *b)
{
    int t;
    if (!b->handle) return;
    /* busy: a closed session still lets go of it */
    for (t = 0; t < 25 && zz9k_free_shared(b->handle) == ZZ9K_BUSY; t++) Delay(1);
    memset(b, 0, sizeof(*b));
}

/* On Zorro III there is room for the full size. A Zorro II card has only 16
   or 80 KB the Amiga can see, shared by everything that uses the card. */
static BOOL zz_alloc(struct ZZDec *z, int codec)
{
    ULONG size;
    if (zz9k_alloc_shared(codec == ZZ9K_CODEC_FLAC ? ZZ_INPUT_FLAC : ZZ_INPUT, 16,
                          ZZ9K_ALLOC_CARD_ONLY, &z->input) != ZZ9K_OK) {
        z->input.handle = 0;
        return FALSE;
    }
    for (size = ZZ_PCM; size >= 8192; size /= 2) {
        if (zz9k_alloc_shared(size, 16, ZZ9K_ALLOC_HOST_WINDOW, &z->pcm) != ZZ9K_OK) z->pcm.handle = 0;
        else if (zz9k_alloc_shared(size / 4, 16, ZZ9K_ALLOC_HOST_WINDOW, &z->stage) != ZZ9K_OK) z->stage.handle = 0;
        else if (z->pcm.data && z->stage.data) return TRUE;
        zz_free(&z->stage);
        zz_free(&z->pcm);
    }
    return FALSE;
}

static void zz_close(struct ZZDec *z)
{
    ZZ9KStreamResult r;
    int t;
    if (!z->session) return;
    for (t = 0; t < 25 && zz9k_stream_close(z->session, 0, &r) == ZZ9K_BUSY; t++) Delay(1);
    z->session = 0;
}

static int zz_begin(struct ZZDec *z, int codec, int bits)
{
    ZZ9KStreamBeginEx b;
    int c, t;
    memset(&b, 0, sizeof(b));
    z->width = bits > 16 ? 4 : 2;
    b.codec = codec;
    b.input_ring_handle = z->input.handle; b.input_ring_capacity = z->input.length;
    b.pcm_ring_handle = z->pcm.handle;     b.pcm_ring_capacity = z->pcm.length;
    b.output_format = bits > 16 ? ZZ9K_FMT_S32BE : ZZ9K_FMT_S16BE;
    b.high_water_bytes = z->pcm.length / 4;
    /* the card lets go of the last session's decoder in the background */
    for (t = 0; ; t++) {
        c = codec == ZZ9K_CODEC_MP3 ? zz9k_stream_begin(&b, &z->r) : zz9k_stream_begin_ex(&b, &z->r);
        if ((c != ZZ9K_BUSY && c != ZZ9K_NO_MEMORY) || t >= 25) break;
        Delay(1);
    }
    if (c != ZZ9K_OK) return c;
    z->session = z->r.session;
    z->off = z->r.pcm_read % z->pcm.length;
    z->seen = z->ack = z->fed = 0;
    return ZZ9K_OK;
}

static ULONG zz_channels(struct ZZDec *z) { return z->r.channels == 1 ? 1 : 2; }

/* the PCM that is waiting, in whole frames */
static ULONG zz_avail(struct ZZDec *z)
{
    ULONG n = z->r.bytes_produced - z->seen;
    return z->r.sample_rate ? n - n % (z->width * zz_channels(z)) : 0;
}

/* copies PCM from the ring into the AHI buffer as 16-bit stereo, at most
   until that is full (which sends it) */
static void zz_take(struct Player *pl, struct ZZDec *z, ULONG bytes)
{
    static WORD tmp[2048];
    ULONG ch = zz_channels(z), step = z->width / 2, unit = z->width * ch;
    if (bytes > (pl->afr - pl->fill) * unit) bytes = (pl->afr - pl->fill) * unit;
    z->seen += bytes;
    z->ack += bytes;
    while (bytes) {
        ULONG n = bytes, first, i, frames;
        WORD *o = pl->buf[pl->cur] + pl->fill * 2;
        const WORD *p = tmp;
        if (n > sizeof(tmp)) n = sizeof(tmp);
        first = z->pcm.length - z->off;
        if (first > n) first = n;
        CopyMem((APTR)((volatile UBYTE *)z->pcm.data + z->off), tmp, first);
        if (n > first) CopyMem((APTR)z->pcm.data, (UBYTE *)tmp + first, n - first);
        z->off = (z->off + n) % z->pcm.length;
        bytes -= n;
        frames = n / unit;
        /* 32-bit samples: the upper word */
        for (i = 0; i < frames; i++, p += step * ch, o += 2) { o[0] = p[0]; o[1] = ch == 2 ? p[step] : p[0]; }
        pl->fill += frames;
    }
    if (pl->fill == pl->afr) ahi_send(pl);
}

/* a command to jump in the file; the caller begins a new session. 0: can't */
static int zz_seek(struct Player *pl, struct CardIn *in)
{
    if (in->codec == ZZ9K_CODEC_MP3) {
        if (!do_seek(pl)) return 0;
        cardin_moved(in);
        return 1;
    }
    if (!in->seekable) return 0;
    ahi_stop(pl);
    seek_done(pl, cardin_seek(in, pl->seek_pm));
    return 1;
}

static int run_zz9k(struct Player *pl, int *finished, int *failed)
{
    static const char *const names[] = { "ZZ9000", "ZZ9000 FLAC", "ZZ9000 Ogg" };
    struct PlayerShared *ps = pl->ps;
    struct CardIn in;
    struct ZZDec z;
    LONG staged, n;
    int result = PC_NONE, begun = 0, started = 0, c;
    int ending, eof_due, relink, bad, idle, busy;
    char why[64];

    *finished = *failed = 0;
    memset(&z, 0, sizeof(z));
    n = cardin_open(&in, &pl->src, CMD_SIGS);
    update_info(pl);
    if (n == SRC_INTR) { result = take_cmd(pl); goto out; }
    if (n < 0) { set_state(pl, PS_ERROR, pl->src.error); *failed = 1; goto out; }

    aw_strlcpy(why, "no card memory for the stream", sizeof(why));
    if (!zz_open(why) || !zz_alloc(&z, in.codec)) goto refuse;
    if (in.codec != ZZ9K_CODEC_MP3) {
        ZZ9KServiceInfo si;
        if (ZZ9KBase->lib_Revision < ZZ9K_REV_STREAM_EX || zz9k_query_service(ZZ9K_SERVICE_AUDIO, &si) != ZZ9K_OK ||
            !(si.flags & (in.codec == ZZ9K_CODEC_FLAC ? ZZ9K_SVC_FLAC : ZZ9K_SVC_VORBIS))) {
            aw_strlcpy(why, in.codec == ZZ9K_CODEC_FLAC ? "firmware without FLAC" : "firmware without Ogg Vorbis", sizeof(why));
            goto refuse;
        }
    }

begin:
    if (zz_begin(&z, in.codec, in.bits) != ZZ9K_OK) {
        aw_strlcpy(why, "the card refused the stream", sizeof(why));
        if (!begun) goto refuse;
        set_state(pl, PS_ERROR, "The ZZ9000 refused the stream");
        *failed = 1;
        goto out;
    }
    if (!begun) {
        ObtainSemaphore(&ps->lock);
        aw_strlcpy(ps->decoder, names[in.codec - ZZ9K_CODEC_MP3], sizeof(ps->decoder));
        if (in.codec != ZZ9K_CODEC_MP3) {
            ps->seekable = in.seekable;
            ps->duration = (in.duration_ms + 500) / 1000;
        }
        ReleaseSemaphore(&ps->lock);
        notify(pl);
        begun = 1;
    }
    staged = 0;
    ending = eof_due = relink = bad = idle = busy = 0;

    /* One small step at a time, never waiting for the card or the source
       while there is something to play, so commands are seen at once. */
    for (;;) {
        ZZ9KStreamResult t;
        ULONG had = z.r.bytes_produced + z.r.bytes_consumed;
        int moved = 0;

        aw_player_beat++;
        if (SetSignal(0, 0) & CMD_SIGS) {
            c = take_cmd(pl);
            if (c == PC_PAUSE && pl->src.is_net) c = PC_STOP;
            c = handle_cmd_playing(pl, c);
            if (c == PC_SEEK) {
                if (zz_seek(pl, &in)) { zz_close(&z); goto begin; }
                c = 0;
            }
            if (c) { result = (c == PC_STOP) ? PC_NONE : c; goto out; }
        }

        if (!staged && !ending) {
            n = cardin_read(&in, (UBYTE *)z.stage.data, z.stage.length, CMD_SIGS,
                            !zz_avail(&z) && (z.r.flags & ZZ9K_RES_NEED_INPUT));
            update_info(pl);
            if (n == SRC_INTR) continue;
            if (n > 0) staged = n;
            else if (n != SRC_WAIT) {
                ending = 1;
                relink = n == CARDIN_NEWLINK;
                bad = n == SRC_ERR;
                /* a Vorbis stream shows its own end, and the card takes an
                   EOF without one for damage */
                eof_due = in.codec != ZZ9K_CODEC_VORBIS;
            }
        }

        /* hand it over when it fits (a full ring takes nothing) */
        if (eof_due || (staged && (!zz_avail(&z) ||
                                   z.fed - z.r.bytes_consumed + staged <= z.input.length))) {
            ZZ9KStreamFeed f;
            f.session = z.session; f.src_handle = z.stage.handle; f.src_offset = 0;
            f.src_length = staged;
            f.flags = eof_due ? ZZ9K_FEED_EOF : 0;
            c = zz9k_stream_feed(&f, &t);
            if (c == ZZ9K_OK) {
                z.r = t;
                busy = 0;
                if (eof_due) eof_due = 0;
                else if (!(t.flags & ZZ9K_RES_BACKPRESSURE)) { z.fed += staged; staged = 0; moved = 1; }
            } else if (c != ZZ9K_BUSY || ++busy > 250) goto broken;
        }

        if (z.r.sample_rate && (!started || z.r.sample_rate != pl->rate)) {
            if (pl->fill) ahi_send(pl);
            pl->rate = z.r.sample_rate;
            ObtainSemaphore(&ps->lock);
            ps->samplerate = pl->rate;
            ReleaseSemaphore(&ps->lock);
            if (!started) set_state(pl, PS_PLAYING, NULL);
            started = 1;
        }

        if (zz_avail(&z)) { zz_take(pl, &z, zz_avail(&z)); moved = 1; }

        /* give the room back; the card decodes on in the same call */
        if (z.ack || ending || !(z.r.flags & ZZ9K_RES_NEED_INPUT)) {
            c = zz9k_stream_read(z.session, z.ack, 0, &t);
            if (c == ZZ9K_OK) { z.r = t; z.ack = 0; busy = 0; }
            else if (c != ZZ9K_BUSY || ++busy > 250) goto broken;
        }

        if (ending && !eof_due && !z.ack && !zz_avail(&z) &&
            ((z.r.flags & ZZ9K_RES_DONE) ||
             (in.codec == ZZ9K_CODEC_VORBIS && (z.r.flags & ZZ9K_RES_NEED_INPUT)) || idle > 50))
            break;
        if (moved || had != z.r.bytes_produced + z.r.bytes_consumed) idle = 0;
        else {
            if (++idle > 500) { c = ZZ9K_OK; goto broken; }
            Delay(1);
        }
    }

    if (relink) { zz_close(&z); goto begin; }
    if (bad) {
        ahi_drain(pl);
        set_state(pl, PS_ERROR, pl->src.error);
        *failed = 1;
    } else
        *finished = 1;
    goto out;

broken:
    if (!started && ps->decoder_pref == DEC_AUTO && in.codec == ZZ9K_CODEC_MP3) {
        /* nobody asked for the card, and nothing has been heard yet */
        aw_strlcpy(why, c == ZZ9K_UNSUPPORTED ? "not this kind of file" : "the card didn't start decoding", sizeof(why));
        goto refuse;
    }
    set_state(pl, PS_ERROR, c == ZZ9K_UNSUPPORTED ? "The ZZ9000 can't decode this kind of file"
                                                  : "The ZZ9000 stopped decoding");
    *failed = 1;
    goto out;

refuse:
    if (in.codec == ZZ9K_CODEC_MP3) {
        /* fall back to the 68k, with the reason on the status line; the
           bytes already read are lost to it, so it starts over */
        ObtainSemaphore(&ps->lock);
        aw_strlcpy(ps->mhi_note, "ZZ9000: ", sizeof(ps->mhi_note));
        strncat(ps->mhi_note, why, sizeof(ps->mhi_note) - 10);
        ReleaseSemaphore(&ps->lock);
        *failed = 2;
    } else {
        /* only the card plays these */
        char msg[AW_STR];
        aw_strlcpy(msg, in.codec == ZZ9K_CODEC_FLAC ? "Can't play FLAC: " : "Can't play Ogg: ", AW_STR);
        strncat(msg, why, AW_STR - strlen(msg) - 1);
        set_state(pl, PS_ERROR, msg);
        *failed = 1;
    }
out:
    zz_close(&z);
    zz_free(&z.stage);
    zz_free(&z.pcm);
    zz_free(&z.input);
    cardin_close(&in);
    return result;
}

/* ---- MHI hardware decoding -------------------------------------------- */

/* MHI's buffers. For dsp3210mpeg (mhimdev) the DSP may read them over the
   bus: in the A3000's own RAM or Chip RAM, as our own DSP decoder's (the
   DSP gets words wrong now and then in a Z3660's RAM; see dspmp3.c) */
static APTR mhi_buf_alloc(ULONG n, int dsp)
{
#if !defined(AW_NO_DSP) && defined(__mc68000__)
    if (dsp) {
        ULONG *p = dspmp3_alloc(n);
        if (p) return p;
    }
#endif
    (void)dsp;
    {
        ULONG *q = AllocVec(n + 16, MEMF_PUBLIC);
        if (!q) return NULL;
        q[0] = 0xFFFFFFFFUL;                    /* ours, not dspmp3's */
        return q + 4;
    }
}

static void mhi_buf_free(APTR m)
{
    ULONG *p = m;
    if (!p) return;
    if (p[-4] == 0xFFFFFFFFUL) { FreeVec(p - 4); return; }
#if !defined(AW_NO_DSP) && defined(__mc68000__)
    dspmp3_free(p);
#endif
}

#define MHI_NBUF   8
#define MHI_BUFMAX 65536            /* allocated */
/* the buffer size used: 16 KB, or ENV:AmiWave/MHIBuf in KB (4 .. 64), to
   try what suits a driver */
static LONG MHI_BUFSZ = 16384;
static void mhi_bufsize(const char *driver)
{
    char v[16];
    LONG kb = 0;
    const char *d;
    MHI_BUFSZ = 16384;
    /* mhiz3660 clicks now and then with 16 KB buffers, not with 32 KB */
    for (d = driver; d && *d; d++)
        if ((d[0] | 32) == 'z' && d[1] == '3' && d[2] == '6' && d[3] == '6' && d[4] == '0') { MHI_BUFSZ = 32768; break; }
    if (GetVar((STRPTR)"AmiWave/MHIBuf", (STRPTR)v, sizeof(v), 0) > 0) {
        const char *p = v;
        while (*p >= '0' && *p <= '9') kb = kb * 10 + (*p++ - '0');
        if (kb >= 4 && kb <= 64) MHI_BUFSZ = kb * 1024;
    }
}

/* the driver's file name without the path and ".library" */
static void mhi_short(const char *path, char *d, int n)
{
    const char *f = path, *p;
    char *e;
    for (p = f; *p; p++) if (*p == '/' || *p == ':') f = p + 1;
    aw_strlcpy(d, *f ? f : "MHI driver", n);
    e = strstr(d, ".library");
    if (e) *e = 0;
}

static void mhi_failed(struct Player *pl, const char *what)
{
    char nm[40];
    mhi_short(pl->ps->mhi_driver, nm, sizeof(nm));
    ObtainSemaphore(&pl->ps->lock);
    aw_strlcpy(pl->ps->mhi_note, nm, sizeof(pl->ps->mhi_note));
    strncat(pl->ps->mhi_note, what, sizeof(pl->ps->mhi_note) - strlen(pl->ps->mhi_note) - 1);
    ReleaseSemaphore(&pl->ps->lock);
}

/* takes back what a driver has finished with, without keeping any of it;
   bounded, in case a driver hands the same buffer back again and again */
static void mhi_drain(struct Library *b, APTR h)
{
    int n;
    for (n = 0; n < 32 && mhi_get_empty(b, h); n++) ;
}

/* lets go of a kept mhimdev decoder (another driver, another decoder, quit) */
static void mhi_release(struct Player *pl)
{
    int i;
    if (!pl->mhi_keep) return;
    mhi_stop(pl->mhi_base, pl->mhi_keep);
    Delay(3);
    mhi_free_decoder(pl->mhi_base, pl->mhi_keep);
    pl->mhi_keep = NULL;
    FreeSignal(pl->mhi_keep_sig);
    for (i = 0; i < 8; i++) { mhi_buf_free(pl->mhi_keep_bufs[i]); pl->mhi_keep_bufs[i] = NULL; }
}

/* the driver's settings (ENV:) were changed: it reads them when it is opened,
   so it is closed here, library and all */
static void mhi_reopen(struct Player *pl)
{
    if (!pl->ps->mhi_reopen) return;
    pl->ps->mhi_reopen = 0;
    mhi_release(pl);
    if (pl->mhi_base) { CloseLibrary(pl->mhi_base); pl->mhi_base = NULL; }
}

/* opens the MHI driver chosen in the settings (kept open between tracks) */
static BOOL want_mhi(struct Player *pl)
{
#ifdef AW_HAVE_MHI
    char path[256];
    ObtainSemaphore(&pl->ps->lock);
    aw_strlcpy(path, pl->ps->mhi_driver, sizeof(path));
    ReleaseSemaphore(&pl->ps->lock);
    mhi_reopen(pl);
    if (pl->ps->decoder_pref != DEC_MHI || !path[0]) { mhi_release(pl); return FALSE; }
    pl->mhi_t0 = ticks50();
    pl->mhi_t_open = 0;
    if (pl->mhi_base && strcmp(path, pl->mhi_path) == 0) return TRUE;
    mhi_release(pl);
    if (pl->mhi_base) { CloseLibrary(pl->mhi_base); pl->mhi_base = NULL; }
    /* a driver can take a while to start its hardware (mhimdev starts
       dsp3210mpeg.device and loads the DSP): say what we wait for */
    mhi_failed(pl, ": starting the driver...");
    ObtainSemaphore(&pl->ps->lock);
    pl->ps->decoder[0] = 0;
    ReleaseSemaphore(&pl->ps->lock);
    notify(pl);
    pl->mhi_base = OpenLibrary((STRPTR)path, 0);
    pl->mhi_t_open = ticks50() - pl->mhi_t0;
    if (!pl->mhi_base && !strchr(path, ':') && !strchr(path, '/')) {
        /* a bare name: look in LIBS:MHI/ like the other MHI players */
        char full[300] = "LIBS:MHI/";
        strncat(full, path, sizeof(full) - 10);
        pl->mhi_base = OpenLibrary((STRPTR)full, 0);
    }
    aw_strlcpy(pl->mhi_path, path, sizeof(pl->mhi_path));
    if (!pl->mhi_base) mhi_failed(pl, " won't open");
    return pl->mhi_base != NULL;
#else
    (void)pl;
    return FALSE;
#endif
}

/* The length of the MPEG audio frame whose header is at p, 0 if it isn't
   one (free format counts as not one) */
static LONG mpa_frame_len(const UBYTE *p)
{
    static const UWORD br[5][15] = {
        { 0, 32, 64, 96, 128, 160, 192, 224, 256, 288, 320, 352, 384, 416, 448 },   /* MPEG1 L1 */
        { 0, 32, 48, 56, 64, 80, 96, 112, 128, 160, 192, 224, 256, 320, 384 },      /* MPEG1 L2 */
        { 0, 32, 40, 48, 56, 64, 80, 96, 112, 128, 160, 192, 224, 256, 320 },       /* MPEG1 L3 */
        { 0, 32, 48, 56, 64, 80, 96, 112, 128, 144, 160, 176, 192, 224, 256 },      /* MPEG2 L1 */
        { 0, 8, 16, 24, 32, 40, 48, 56, 64, 80, 96, 112, 128, 144, 160 }            /* MPEG2 L2, L3 */
    };
    static const UWORD sr[3] = { 44100, 48000, 32000 };
    int ver, lay, bi, si, pad, t;
    ULONG rate, bps;
    if (p[0] != 0xff || (p[1] & 0xe0) != 0xe0) return 0;
    ver = (p[1] >> 3) & 3;          /* 0 MPEG2.5, 2 MPEG2, 3 MPEG1 */
    lay = (p[1] >> 1) & 3;          /* 1 L3, 2 L2, 3 L1 */
    bi = p[2] >> 4;
    si = (p[2] >> 2) & 3;
    pad = (p[2] >> 1) & 1;
    if (ver == 1 || lay == 0 || bi == 0 || bi == 15 || si == 3) return 0;
    rate = sr[si] >> (ver == 3 ? 0 : ver == 2 ? 1 : 2);
    t = ver == 3 ? 3 - lay : (lay == 3 ? 3 : 4);
    bps = (ULONG)br[t][bi] * 1000;
    if (lay == 3) return (LONG)((12 * bps / rate + pad) * 4);
    if (lay == 1 && ver != 3) return (LONG)(72 * bps / rate + pad);
    return (LONG)(144 * bps / rate + pad);
}

/* where the last whole frame in buf ends: the frames are followed from the
   first header that has a second one right after it. len when the data
   doesn't look like MPEG audio (then it all goes as it is) */
static LONG mpa_cut(const UBYTE *buf, LONG len)
{
    LONG p, f;
    for (p = 0; p + 4 <= len; p++) {
        f = mpa_frame_len(buf + p);
        if (f && p + f + 4 <= len && mpa_frame_len(buf + p + f)) break;
    }
    if (p + 4 > len) return len;
    for (;;) {
        f = mpa_frame_len(buf + p);
        if (!f) return len;                 /* lost the frames (a tag?): send it all */
        if (p + f > len) return p > 0 ? p : len;
        p += f;
        if (p + 4 > len) return p == len ? len : p;
    }
}

/* Reads up to MHI_BUFSZ bytes; 0 at the end, SRC_INTR / SRC_ERR as
   src_read. Each buffer ends where an MPEG frame ends, and the start of
   the next frame waits for the next buffer: a driver that decodes every
   buffer on its own then never sees half a frame (that clicks) */
static UBYTE mhi_carry[4096];
static LONG mhi_carry_n;

static LONG mhi_fill(struct Player *pl, UBYTE *buf, int wait)
{
    LONG got = 0, cut;
    int end = 0;
    if (mhi_carry_n) {
        memcpy(buf, mhi_carry, mhi_carry_n);
        got = mhi_carry_n;
        mhi_carry_n = 0;
    }
    while (got < MHI_BUFSZ) {
        LONG n = src_poll(&pl->src, buf + got, MHI_BUFSZ - got, CMD_SIGS, wait);
        if (n == SRC_WAIT && got) break;
        if (n < 0) return got ? got : n;
        if (n == 0) { end = 1; break; }
        got += n;
        update_info(pl);
        if (pl->src.is_net && got >= MHI_BUFSZ / 2) break;   /* don't sit on a slow stream */
    }
    if (end || got < 8) return got;
    cut = mpa_cut(buf, got);
    if (cut < got && got - cut <= (LONG)sizeof(mhi_carry)) {
        mhi_carry_n = got - cut;
        memcpy(mhi_carry, buf + cut, mhi_carry_n);
        got = cut;
    }
    return got;
}

/* Plays the open source through the MHI driver. The driver decodes and
   plays on its own hardware, so no audio reaches AmiWave: the visualiser
   shows an animation instead of the music's spectrum.

   Drivers differ in the details, so this is careful:
   - MHIGetEmpty may hand back only the newest of several finished buffers
     (the Z3660 driver does): a returned buffer frees every buffer queued
     before it too.
   - Not every driver signals reliably, so the loop also polls 25 times a
     second.
   - A driver that ran dry may need MHIStop + MHIPlay to start again. */
/* the DSP is about to be needed: have DSP Fractal let go of it, if it runs
   (it does within a tenth of a second; not waited for longer than 2) */
/* the DSP failed this often: the next tracks don't try it again (each time
   costs seconds of silence), until the user chooses the decoder again */
static void dsp_gave_up(struct Player *pl, int which)
{
    if (!(pl->ps->dsp_off & which))
        aw_log(which == 1 ? "dsp3210mpeg doesn't work: the next tracks don't try it (choose the decoder again to)"
                          : "68k+DSP doesn't work: the next tracks don't try it (choose the decoder again to)", pl);
    pl->ps->dsp_off |= which;
    pl->dsp_fails = 0;
}

static void dsp_claim(struct PlayerShared *ps)
{
#if !defined(AW_NO_DSP)
    int i;
    ps->dsp_want = 1;
    for (i = 0; i < 100; i++) {
        struct AWMeter *m;
        int held = 0;
        Forbid();
        m = (struct AWMeter *)FindSemaphore((STRPTR)AW_METER_NAME);
        if (m && m->version >= 4) { m->dsp_wanted = 1; held = m->guest_dsp != 0; }
        Permit();
        if (!held) break;
        Delay(1);
    }
#else
    (void)ps;
#endif
}

static int run_mhi(struct Player *pl, int *finished, int *failed)
{
    struct PlayerShared *ps = pl->ps;
    struct Library *b = pl->mhi_base;
    UBYTE *bufs[MHI_NBUF];
    LONG sizes[MHI_NBUF];
    ULONG seq[MHI_NBUF], next_seq = 1;  /* 0: not queued */
    int i, queued = 0, eof = 0, result = PC_NONE, last_vol = -1, started = 0, dry = 0, vol_full = 100;
    int vol_pm = 1000;              /* the equaliser's turn-down, permille of the volume */
    int last_eq = -1, eq10 = 0, eq3 = 0, has_pre = 0, mdev = 0, was_empty = 0;
    ULONG t_q1 = 0, t_spec = 0;         /* 1/50 s: the first MHIQueueBuffer, the spectra */
    ULONG spec_acc = 0, spec_win = pl_eclock();   /* E-clock: the 68k's time in the spectra */
    struct { int i; LONG off; } spq[MHI_NBUF];    /* buffers whose spectra are still to read, oldest first */
    int spq_n = 0, spec_skip = 0;
    ULONG spec_t = 0;
    LONG spec_budget = 0;
    ULONG tail = 0;                     /* polls since the last buffer went to the driver */
    unsigned long long done = 0;        /* audio bytes played (returned by the driver) */
    unsigned long long qbytes = 0;      /* audio bytes given to the driver */
    ULONG returned = 0;                 /* buffers the driver gave back */
    ULONG play_t0 = 0, pause_t0 = 0;    /* 1/50 s: when playing started (less pauses) */
    char times0[100];                   /* ps->mhi_times without the live part */
    int mtail = 0;
    int fresh = 1;                      /* a new decoder (mhimdev: the DSP isn't started) */
    int dsp_check = 0, dsp_retries = 0; /* mhimdev: watch a fresh start for a DSP that didn't wake */
    ULONG last_ret = 0, ret_t = 0;      /* mhimdev: when a buffer last came back (1/50 s) */
    ULONG last_w = 0, w_t = 0;          /* ... and when its play task last wrote sound (audio.device) */
    int w_seen = 0;
    int stalls = 0;                     /* mhimdev: restarts after it stopped mid-track */
    ULONG stall_t = 250;                /* ticks with no buffer back that count as stopped */
    int stuck;
    ULONG base_ms = 0;
    int starved = 0, loops = 0;         /* a stream ran dry; the driver doesn't say so itself */
    ULONG net_rx = 0, net_t = ticks50(), dry_t = 0;
    ULONG card_fifo = 0;                /* bytes its driver keeps filled on the card */
    BYTE sig;
    APTR h = NULL;
    /* the visualiser: spectra read from the data on its way to the driver,
       shown when that part of the stream is playing (estimated from the
       bytes the driver has taken and the time since) */
    struct Mp3Spec *spec = mp3spec_new();
    ULONG clock_ticks = 0, clock_pos = 0, shown_pos = (ULONG)~0;
    int clock_run = 0;
    unsigned char lgb[MSPEC_BINS];

    *finished = 0;
    *failed = 0;
    ps->dec_pct = ps->synth_pct = 0;
    ps->dec_pm = 0;
    ps->mhi_dry = 0;
    ps->mhi_back = 0;
    ps->mhi_held = 0;
    ps->net_kb = 0;
    mhi_carry_n = 0;
    mhi_bufsize(ps->mhi_driver);
    if (!mhi_drives_dsp(ps->mhi_driver)) ps->dsp_want = 0;      /* the DSP is free from here on */
    dsp_check = !pl->mhi_keep;
    if (pl->mhi_keep) {
        fresh = 0;
        /* mhimdev's decoder from the last track: ready at once */
        h = pl->mhi_keep;
        sig = pl->mhi_keep_sig;
        for (i = 0; i < MHI_NBUF; i++) { bufs[i] = pl->mhi_keep_bufs[i]; seq[i] = 0; sizes[i] = 0; }
        pl->mhi_keep = NULL;
        mhi_drain(b, h);                        /* anything left from before */
        SetSignal(0, 1UL << sig);
    } else {
    if (mhi_drives_dsp(ps->mhi_driver)) {                   /* dsp3210mpeg.device */
        dsp_claim(ps);
#if defined(__mc68000__) && !defined(AW_NO_DSP)
        dspidle_offer();        /* for DSP Monitor, whenever it is opened */
#endif
    }
    {
        int dspbufs = 0;            /* dsp3210mpeg: its buffers as always (AllocVec) */
        for (i = 0; i < MHI_NBUF; i++) { bufs[i] = mhi_buf_alloc(MHI_BUFMAX, dspbufs); seq[i] = 0; sizes[i] = 0; }
    }
    sig = AllocSignal(-1);
    for (i = 0; i < MHI_NBUF; i++) if (!bufs[i]) break;
    }
    if (!h && sig >= 0 && i == MHI_NBUF) {
        int tries;
        mhi_failed(pl, ": getting a decoder...");
        notify(pl);
        /* a driver may need a moment to get its hardware back (the DSP was
           just let go of, or the last track's decoder is still closing) */
        for (tries = 0; tries < 6 && !(h = mhi_alloc_decoder(b, FindTask(NULL), 1UL << sig)); tries++)
            Delay(10);
    }
    if (!h) {
        /* say as much as we can find out about why */
        const char *why = " refused to start";
        if (strstr(ps->mhi_driver, "mdev") || strstr(ps->mhi_driver, "MDEV")) {
            BPTR l = Lock((STRPTR)"DEVS:dsp3210mpeg.device", ACCESS_READ);
            int p = dsp_probe();
            char ev[64];
            /* mhimdev reads the device's name and unit from ENV:MHIMDEV */
            if (GetVar((STRPTR)"MHIMDEV", (STRPTR)ev, sizeof(ev), 0) <= 0) why = " refused: set ENV:MHIMDEV (see readme)";
            else if (!l) why = " refused: no DEVS:dsp3210mpeg.device";
            else if (p == 0) why = " refused: the DSP is in use";
            else if (p == 1) why = " refused (the DSP is free)";
            if (l) UnLock(l);
        }
        mhi_failed(pl, why);
        if (sig >= 0) FreeSignal(sig);
        for (i = 0; i < MHI_NBUF; i++) mhi_buf_free(bufs[i]);
        *failed = 1;
        return PC_NONE;
    }

    {
        ULONG dec = ticks50() - pl->mhi_t0;
        dec = dec > pl->mhi_t_open ? dec - pl->mhi_t_open : 0;
        pl->mhi_t_open |= dec << 16;    /* decoder time in the upper half */
    }
    ObtainSemaphore(&ps->lock);
    {   /* say which driver plays: "DSP decoding" for dsp3210mpeg's
           mhimdev, otherwise "MHI" and the driver's name */
        char nm[40];
        const char *f;
        int k;
        mhi_short(ps->mhi_driver, nm, sizeof(nm));
        for (k = 0; nm[k]; k++) if (nm[k] >= 'A' && nm[k] <= 'Z') nm[k] += 32;
        f = nm;
        if (strncmp(f, "mhi", 3) == 0 && f[3]) f += 3;     /* mhiz3660 -> z3660 */
        if (strstr(nm, "mdev") || strstr(nm, "dsp")) {
            aw_strlcpy(ps->decoder, "DSP decoding", sizeof(ps->decoder));
            mdev = 1;
            p2a_watch(1);               /* to see its sound stop, not only its buffers */
            last_w = p2a_dsp_writes();
        }
        else {
            aw_strlcpy(ps->decoder, "MHI ", sizeof(ps->decoder));
            aw_strlcpy(ps->decoder + 4, f, sizeof(ps->decoder) - 4);
        }
        ps->mhi_note[0] = 0;
    }
    ReleaseSemaphore(&ps->lock);

    /* MHI says volume 100 is 0 dB, but the Z3660 driver and older ZZ9000
       ones take 50 as 0 dB and 100 as +6 dB (which clips: static). ZZ9000
       drivers that report a volume control keep to MHI's scale. */
    {
        const char *nm = (const char *)(aw_uptr)mhi_query(b, MHIQ_DECODER_NAME);
        char both[200];
        int k;
        /* the driver's own name and its file name, in capitals */
        aw_strlcpy(both, nm ? nm : "", 100);
        strcat(both, " ");
        strncat(both, ps->mhi_driver, sizeof(both) - strlen(both) - 1);
        for (k = 0; both[k]; k++) if (both[k] >= 'a' && both[k] <= 'z') both[k] -= 32;
        vol_full = 100;
        if (strstr(both, "Z3660") ||
            (strstr(both, "ZZ9") && mhi_query(b, MHIQ_VOLUME_CONTROL) != 1))      /* ZZ9000 (AX) */
            vol_full = 50;
        /* half of FIFOSIZE in their MHI drivers */
        if (strstr(both, "Z3660")) { loops = 1; card_fifo = 1152 * 4 * 8 / 2; }
        else if (strstr(both, "ZZ9")) { loops = 1; card_fifo = 1152 * 4 / 2; }
    }

    eq10 = mhi_query(b, MHIQ_10_BAND_EQ) == 1;
    eq3 = mhi_query(b, MHIQ_BASS_CONTROL) == 1;
    has_pre = mhi_query(b, MHIQ_PREFACTOR_CONTROL) == 1;

    for (;;) {
        int c, busy = 0;

        /* the equaliser preset (0 .. 50 flat .. 100 is taken as -12 .. +12 dB) */
        if (mdev && (int)ps->eq_seq != last_eq) last_eq = (int)ps->eq_seq;   /* mhimdev: leave its sound alone */
        if ((int)ps->eq_seq != last_eq) {
            signed char g[MHI_EQ_BANDS];
            int k, boost = 0;
            last_eq = (int)ps->eq_seq;
            for (k = 0; k < MHI_EQ_BANDS; k++) g[k] = ps->eq_on ? ps->eq_band[k] : 0;
            for (k = 0; k < MHI_EQ_BANDS; k++) if (g[k] > boost) boost = g[k];
            if (eq10)
                for (k = 0; k < MHI_EQ_BANDS; k++)
                    mhi_set_param(b, h, mhi_eq_band[k], (ULONG)(50 + g[k] * 50 / 12));
            else if (eq3) {
                mhi_set_param(b, h, MHIP_BASS, (ULONG)(50 + (g[0] + g[1] + g[2]) * 50 / 36));
                mhi_set_param(b, h, MHIP_MID, (ULONG)(50 + (g[4] + g[5]) * 50 / 24));
                mhi_set_param(b, h, MHIP_TREBLE, (ULONG)(50 + (g[7] + g[8] + g[9]) * 50 / 36));
            }
            /* The level: the preamp, turned down by the largest boost so
               nothing clips - the same as the 68k decoders do it, so both
               sound as loud. Done with the volume (permille), as drivers
               don't agree on what their "prefactor" means (mhiz3660 seems
               to leave it alone), and the prefactor left neutral */
            if (eq10 || eq3) {
                static const UWORD db_pm[25] = {   /* 10^(-dB/20), 0 .. 24 dB */
                    1000, 891, 794, 708, 631, 562, 501, 447, 398, 355, 316, 282, 251,
                    224, 200, 178, 158, 141, 126, 112, 100, 89, 79, 71, 63 };
                int pre = ps->eq_on ? ps->eq_pre : 0, head = 0, att;
                for (k = 0; k < MHI_EQ_BANDS; k++) if (g[k] + pre > head) head = g[k] + pre;
                att = head - pre;                       /* dB down */
                vol_pm = att <= 0 ? 1000 : att > 24 ? 63 : db_pm[att];
                if (has_pre) mhi_set_param(b, h, MHIP_PREFACTOR, 50);
                last_vol = -1;                          /* sends the volume again */
            }
            (void)boost;
        }

        aw_player_beat++;
        /* commands first */
        if (SetSignal(0, 0) & CMD_SIGS) {
            c = take_cmd(pl);
            if (c == PC_PAUSE) {
                if (pl->src.is_net) { result = PC_NONE; break; }   /* live: stop */
                mhi_pause(b, h);
                pause_t0 = ticks50();
                set_state(pl, PS_PAUSED, NULL);
                do {
                    Wait(CMD_SIGS);
                    c = take_cmd(pl);
                } while (c == PC_NONE);
                play_t0 += ticks50() - pause_t0;      /* the pause doesn't count */
                ret_t += ticks50() - pause_t0;
                w_t = ticks50();
                w_seen = 0;
                if (c == PC_RESUME || c == PC_PAUSE) {
                    clock_run = 0;
                    mhi_play(b, h);
                    set_state(pl, PS_PLAYING, NULL);
                    c = PC_NONE;
                }
            }
            if (c == PC_SEEK) {
                if (pl->src.seekable && src_seek(&pl->src, pl->seek_pm) == 0) {
                    mhi_carry_n = 0;
                    spq_n = 0;
                    mhi_stop(b, h);                   /* the driver forgets every buffer */
                    mhi_drain(b, h);                  /* buffers from before the stop */
                    for (i = 0; i < MHI_NBUF; i++) seq[i] = 0;
                    queued = 0;
                    eof = 0;
                    done = 0;
                    qbytes = 0;
                    mtail = 0;
                    base_ms = (ULONG)((unsigned long long)pl->src.mi.duration_ms * pl->seek_pm / 1000);
                    started = 0;
                    if (spec) mp3spec_reset(spec, 0);
                    clock_run = 0;
                }
                c = PC_NONE;
            }
            if (c != PC_NONE && c != PC_RESUME) {
                result = (c == PC_STOP) ? PC_NONE : c;
                break;
            }
        }

        /* dsp3210mpeg sometimes fails to wake the DSP when it starts (seen
           on a Z3660): then it never gives a buffer back, where a working
           one gives back about one a second. 6 s of playing with none back:
           a new decoder (the DSP started again), and the file from where it
           was (a stream carries on), at most twice */
        /* ... and dsp3210mpeg can also stop mid-track (no error, its play
           task just waits for ever: through Paula too). Holding buffers,
           none back for 5 s: started again the same way, from where it was
           playing, up to 5 times a track */
        if (mdev && started && returned != last_ret) { last_ret = returned; ret_t = ticks50(); }
        if (mdev) {
            ULONG w = p2a_dsp_writes();
            if (w != last_w) { last_w = w; w_t = ticks50(); w_seen = started; }
            if (!started) w_seen = 0;           /* (re)starting, a seek: wait for its sound again */
        }
        /* how long without a buffer back counts as stopped: 2.5 s, or a
           buffer's playing time and a half when buffers are longer than that */
        {
            ULONG kbps = ps->bitrate ? ps->bitrate : 128;
            stall_t = (ULONG)MHI_BUFSZ * 8 * 50 / (kbps * 1000) * 3 / 2 + 25;
            if (stall_t < 125) stall_t = 125;
        }
        /* stopped again after 5 restarts: give up on the DSP for this track
           and decode on the 68k from where it was (the caller goes on) */
        /* stopped: no buffer back for stall_t, or (seen through audio.device)
           no sound written for 2 s: its play task stuck while its MHI side
           may still take buffers - that is the half second heard over and over */
        stuck = mdev && started && !eof && ticks50() - play_t0 > stall_t &&
                ((returned && queued >= 2 && ticks50() - ret_t > stall_t) ||
                 (w_seen && ticks50() - w_t > 100));
        if (stuck && stalls >= 5) {
            ULONG at = ps->elapsed_ms;
            if (pl->src.seekable && pl->src.mi.duration_ms &&
                src_seek(&pl->src, (int)(at * 1000ULL / pl->src.mi.duration_ms)) == 0)
                seek_done(pl, at);
            mhi_failed(pl, ": the DSP keeps stopping");
            *failed = 2;
            break;
        }
        if (stuck && stalls < 5) {
            ULONG at = ps->elapsed_ms;
            stalls++;
            dsp_check = 1;
            dsp_retries = 0;
            returned = 0;                       /* taken as a fresh start below */
            last_ret = 0;
            play_t0 = ticks50() - 301;          /* ... and at once */
            base_ms = at;                       /* from where it was playing */
            qbytes = 0;
            w_seen = 0;
        }
        if (mdev && dsp_check && started && !returned && ticks50() - play_t0 > 300) {
            if (dsp_retries >= 2) {
                /* started again twice and still nothing back: give up on
                   dsp3210mpeg for this track and decode on the 68k from
                   where it was (the caller goes on) */
                if (pl->src.seekable && pl->src.mi.duration_ms &&
                    src_seek(&pl->src, (int)(base_ms * 1000ULL / pl->src.mi.duration_ms)) == 0)
                    seek_done(pl, base_ms);
                mhi_failed(pl, ": the DSP didn't answer");
                *failed = 2;
                break;
            }
            else {
                APTR nh;
                dsp_retries++;
                mhi_stop(b, h);
                Delay(3);
                mhi_free_decoder(b, h);
                h = NULL;
                set_state(pl, PS_BUFFERING, "DSP not answering - starting it again");
                Delay(25);
                for (i = 0; i < 6 && !(nh = mhi_alloc_decoder(b, FindTask(NULL), 1UL << sig)); i++) Delay(10);
                if (!nh) {
                    if (pl->src.seekable && pl->src.mi.duration_ms &&
                        src_seek(&pl->src, (int)(base_ms * 1000ULL / pl->src.mi.duration_ms)) == 0)
                        seek_done(pl, base_ms);
                    mhi_failed(pl, ": the DSP didn't start");
                    *failed = 2;
                    break;
                }
                h = nh;
                SetSignal(0, 1UL << sig);
                mhi_carry_n = 0;
                spq_n = 0;
                for (i = 0; i < MHI_NBUF; i++) seq[i] = 0;
                queued = 0;
                mtail = 0;
                if (pl->src.seekable && pl->src.mi.duration_ms &&
                    src_seek(&pl->src, (int)(base_ms * 1000ULL / pl->src.mi.duration_ms)) == 0) {
                    eof = 0;
                    done = 0;
                    qbytes = 0;
                } else
                    base_ms += (ULONG)(ps->bitrate ? qbytes * 8 / ps->bitrate : 0);
                started = 0;
                fresh = 1;
                last_vol = -1;
                if (spec) mp3spec_reset(spec, 0);
                clock_run = 0;
                continue;
            }
        }

        /* the spectra of the queued buffers, a slice each time round (and
           all of a buffer before it is filled again) */
        #define SPEC_FEED(limit, upto) do { \
            LONG left_ = (limit); \
            ULONG e0_ = pl_eclock(), e1_; \
            while (spq_n > 0 && (left_ > 0 || (upto) >= 0)) { \
                int bi_ = spq[0].i; \
                LONG k_ = sizes[bi_] - spq[0].off; \
                if ((upto) < 0 && k_ > left_) k_ = left_; \
                if (k_ > 0) mp3spec_feed(spec, bufs[bi_] + spq[0].off, k_); \
                spq[0].off += k_; left_ -= k_; \
                if (spq[0].off >= sizes[bi_]) { \
                    int q_; \
                    for (q_ = 1; q_ < spq_n; q_++) spq[q_ - 1] = spq[q_]; \
                    spq_n--; \
                    if (bi_ == (upto)) break; \
                } \
            } \
            e1_ = pl_eclock(); \
            spec_acc += e1_ - e0_; \
            if (e1_ - spec_win > 2 * pl_eclock_hz) { \
                ps->dec_pct = (UBYTE)((unsigned long long)spec_acc * 100 / (e1_ - spec_win)); \
                ps->synth_pct = 0; \
                spec_acc = 0; \
                spec_win = e1_; \
            } \
        } while (0)
        if (spec && started && ps->spec_off) { spq_n = 0; spec_skip = 1; ps->dec_pct = 0; }
        if (spec && spq_n) {
            /* at about twice the speed the music plays (not as fast as the
               68k can), so the work is spread out evenly instead of a burst
               each time the driver takes a buffer */
            ULONG now_ = pl_eclock(), rate_ = (ps->bitrate ? ps->bitrate : 192) * 1000 / 8 * 2;
            if (!spec_t) spec_t = now_;
            spec_budget += (LONG)((unsigned long long)(now_ - spec_t) * rate_ / pl_eclock_hz);
            spec_t = now_;
            if (spec_budget > 8192) spec_budget = 8192;
            if (spec_budget >= 512) { LONG b_ = spec_budget; SPEC_FEED(b_, -1); spec_budget = 0; }
        }

        /* buffers the driver has finished with: that one and all before it */
        {
            APTR e;
            int guard = MHI_NBUF * 2;           /* a driver that keeps answering doesn't hang us */
            while (guard-- > 0 && (e = mhi_get_empty(b, h)) != NULL) {
                ULONG upto = 0;
                for (i = 0; i < MHI_NBUF; i++) if (bufs[i] == e) upto = seq[i];
                if (!upto) continue;                /* one from before a stop */
                for (i = 0; i < MHI_NBUF; i++)
                    if (seq[i] && seq[i] <= upto) { seq[i] = 0; queued--; done += sizes[i]; returned++; ps->mhi_back = returned; ps->mhi_held = (UWORD)queued; }
                busy = 1;
            }
            /* every buffer back while playing: the driver has (nearly) run
               out of music - counted for the status line ("MHI ran dry") */
            if (started && !eof && queued == 0) {
                if (!was_empty) ps->mhi_dry++;
                was_empty = 1;
            } else if (queued > 0)
                was_empty = 0;
        }

        /* keep every free buffer filled and queued, oldest data first */
        for (i = 0; i < MHI_NBUF && !eof; i++) {
            LONG n;
            if (seq[i]) continue;
            if (spec) {
                int q;
                for (q = 0; q < spq_n; q++) if (spq[q].i == i) { SPEC_FEED(0, i); break; }
            }
            if (pl->src.is_net && started && !mdev) {
                /* a stream, playing: never wait for it in here. The card's
                   buffer (Z3660, ZZ9000) plays out meanwhile, and their
                   drivers don't say when: the card then plays its last
                   half second over and over. So just before that, pause */
                ULONG sec = (ps->bitrate ? ps->bitrate : 128) * 125, least = sec > 16384 ? 16384 : sec;
                LONG r = src_pump(&pl->src);
                if (net_rx != aw_net_rx) { net_rx = aw_net_rx; net_t = ticks50(); }
                if (starved) least *= 2;
                if (r != SRC_ERR && !pl->src.eof && src_buffered(&pl->src) < (LONG)least) {
                    if (ticks50() - net_t > 12 * 50) {
                        set_state(pl, PS_ERROR, "Stream timed out");
                        result = PC_NONE;
                        goto out;
                    }
                    if (queued) dry_t = 0;
                    else if (!dry_t) dry_t = ticks50() | 1;
                    else if (!starved && loops && ticks50() - dry_t > card_fifo * 45 / sec) {
                        starved = 1;
                        mhi_pause(b, h);
                        set_state(pl, PS_BUFFERING, "Buffering...");
                        aw_log("the stream ran dry: waiting for more", pl);
                    }
                    break;
                }
                dry_t = 0;
                n = mhi_fill(pl, bufs[i], 0);
                if (n == SRC_WAIT) break;
            } else
                n = mhi_fill(pl, bufs[i], 1);
            if (n == SRC_INTR) break;
            if (n == SRC_ERR) {
                set_state(pl, PS_ERROR, pl->src.error);
                result = PC_NONE;
                goto out;
            }
            if (n == 0) { eof = 1; break; }
            if (!started && !ps->samplerate) {
                /* the driver tells us nothing about the stream: read its first frame */
                struct Mp3Info mi;
                if (mp3_info(&mi, bufs[i], n, n)) {
                    ObtainSemaphore(&ps->lock);
                    ps->samplerate = mi.samplerate;
                    if (!ps->bitrate) ps->bitrate = mi.bitrate / 1000;
                    ReleaseSemaphore(&ps->lock);
                }
            }
            sizes[i] = n;
            if (started && spec && ps->spec_off) {
                /* the visualiser is off: no spectra (and start again from
                   the right place when it comes back) */
                spq_n = 0;
                spec_skip = 1;
            } else if (started && spec) {
                /* playing: the spectra of this buffer are read a slice at a
                   time below (all at once made the 68k jump every buffer) */
                if (spec_skip) { mp3spec_reset(spec, (unsigned long)qbytes); spec_skip = 0; }
                spq[spq_n].i = i; spq[spq_n].off = 0;
                spq_n++;
            } else {
                ULONG t = ticks50(), e0 = pl_eclock(), e1;
                if (spec) mp3spec_feed(spec, bufs[i], n);
                if (!started) t_spec += ticks50() - t;
                e1 = pl_eclock();
                spec_acc += e1 - e0;
                if (e1 - spec_win > 2 * pl_eclock_hz) {
                    /* the visualiser's share of the 68k (shown as "68k spectrum") */
                    ps->dec_pct = (UBYTE)((unsigned long long)spec_acc * 100 / (e1 - spec_win));
                    ps->synth_pct = 0;
                    spec_acc = 0;
                    spec_win = e1;
                }
            }
            if (mdev && fresh && !started) {
                /* a new mhimdev decoder starts the DSP at its first buffer,
                   and the Amiga hardly moves meanwhile: let the GUI put up
                   its "please wait" window first */
                int w;
                ps->mhi_warmup_shown = 0;
                ps->mhi_warmup = 1;
                notify(pl);
                for (w = 0; w < 25 && !ps->mhi_warmup_shown; w++) Delay(2);
                Delay(10);              /* let the window draw */
            }
            {
                ULONG t = ticks50(), ok = mhi_queue_buffer(b, h, bufs[i], n);
                if (ps->mhi_warmup) { ps->mhi_warmup = 0; fresh = 0; notify(pl); }
                t = ticks50() - t;
                if (!started && t > t_q1) t_q1 = t;     /* the slowest one before playing */
                if (!ok) break;
            }
            seq[i] = next_seq++;
            queued++;
            if (starved) {
                starved = 0;
                mhi_play(b, h);
                set_state(pl, PS_PLAYING, NULL);
                aw_log("playing on", pl);
            }
            qbytes += (ULONG)n;
            busy = 1;
            /* mhimdev takes one buffer at once, but holds up the next ones
               until it plays: start it now, queue the rest after */
            if (mdev && !started) break;
        }

        /* mhimdev: play from the first buffer on (it seems to hold up each
           buffer queued before MHIPlay) */
        if (!started && queued > 0 && (queued >= MHI_NBUF / 2 || eof || mdev)) {
            char o[12], d[12], q[12], p[12], q1[12], sp[12];
            ULONG tq = ticks50(), tp;
            BYTE pri;
            clock_run = 0;
            /* a driver may work for a long time in MHIPlay (mhimdev starts
               the DSP there); below the GUI's priority that doesn't stop
               AmiWave's window, as long as the driver lets others run */
            pri = SetTaskPri(FindTask(NULL), -1);
            mhi_play(b, h);
            SetTaskPri(FindTask(NULL), pri);
            tp = ticks50();
            /* how long each step took, for Show timings */
            tsec(o, pl->mhi_t_open & 0xffff);
            tsec(d, pl->mhi_t_open >> 16);
            tsec(q, tq - pl->mhi_t0 - (pl->mhi_t_open & 0xffff) - (pl->mhi_t_open >> 16));
            tsec(p, tp - tq);
            tsec(q1, t_q1);
            tsec(sp, t_spec);
            ObtainSemaphore(&ps->lock);
            sprintf(times0, "open %s dec %s queue %s (max %s spec %s) play %s s", o, d, q, q1, sp, p);
            aw_strlcpy(ps->mhi_times, times0, sizeof(ps->mhi_times));
            ReleaseSemaphore(&ps->lock);
            set_state(pl, PS_PLAYING, NULL);
            if (ps->is_stream) aw_log("playing the stream (MHI)", pl);
            started = 1;
            net_t = ticks50();
            play_t0 = ticks50();
            dry = 0;
        }
        if (ps->volume != last_vol) {
            last_vol = ps->volume;
            {
                ULONG v = (ULONG)last_vol * vol_full * vol_pm / (64 * 1000);
                if (v > 100) v = 100;
                mhi_set_param(b, h, MHIP_VOLUME, v);
            }
        }

        /* elapsed time from the bytes played */
        {
            ULONG ms;
            if (pl->src.seekable && pl->src.mi.bytes)
                ms = base_ms + (ULONG)(done * pl->src.mi.duration_ms / pl->src.mi.bytes);
            else
                ms = base_ms + (ULONG)(ps->bitrate ? done * 8 / ps->bitrate : 0);
            if (mdev && started) {
                /* mhimdev gives buffers back late or not at all: count the
                   time since it started playing, but never past the data
                   it has been given */
                ULONG run = (ticks50() - play_t0) * 20, qms;
                if (pl->src.seekable && pl->src.mi.bytes)
                    qms = (ULONG)(qbytes * pl->src.mi.duration_ms / pl->src.mi.bytes);
                else
                    qms = (ULONG)(ps->bitrate ? qbytes * 8 / ps->bitrate : 0);
                if (run > qms) run = qms;
                ms = base_ms + run;
                /* the whole file given and played out: the track is over */
                if (eof && run >= qms) {
                    if (++mtail > 25) { *finished = 1; break; }
                }
                {   /* show what the driver holds, for Show timings */
                    static ULONG lastsec;
                    if (ms / 1000 != lastsec) {
                        lastsec = ms / 1000;
                        ObtainSemaphore(&ps->lock);
                        sprintf(ps->mhi_times, "%s  holds %d/%d back %lu", times0, queued, MHI_NBUF, (unsigned long)returned);
                        ps->mhi_back = returned;
                        ps->mhi_held = (UWORD)queued;
                        ReleaseSemaphore(&ps->lock);
                    }
                }
            }
            if (!mdev && started) {
                /* the driver gives a buffer back when it has finished with
                   it, so `done` moves in steps of a whole buffer (64 KB is
                   seconds of music). Between them run a clock at real time,
                   never behind what the driver has finished, nor more than
                   a buffer ahead of it */
                ULONG lo = ms - base_ms, hi, run = (ticks50() - play_t0) * 20;
                if (pl->src.seekable && pl->src.mi.bytes)
                    hi = lo + (ULONG)((unsigned long long)MHI_BUFSZ * pl->src.mi.duration_ms / pl->src.mi.bytes);
                else
                    hi = lo + (ULONG)(ps->bitrate ? (ULONG)MHI_BUFSZ * 8 / ps->bitrate : 0);
                if (run < lo || run > hi) {
                    run = run < lo ? lo : hi;
                    play_t0 = ticks50() - run / 20;
                }
                ms = base_ms + run;
            }
            if (ms / 1000 != ps->elapsed) {
                ObtainSemaphore(&ps->lock);
                ps->elapsed = ms / 1000;
                ps->elapsed_ms = ms;
                ReleaseSemaphore(&ps->lock);
                notify(pl);
            }
        }

        if (started && eof && queued == 0) {
            /* The driver has taken all the data; what it holds in its own
               buffer still has to play out. Not every driver says when
               (the Z3660's never reports "out of data"), so also give it
               the time that much audio takes, at most 6 seconds. */
            ULONG kbps = ps->bitrate ? ps->bitrate : 128;
            ULONG polls = 50 + 36864UL * 8 / kbps / 40;     /* 2 s + a 36 KB buffer */
            ULONG st = mhi_get_status(b, h);
            if (polls > 150) polls = 150;
            if (st == MHIF_OUT_OF_DATA || st == MHIF_STOPPED || ++tail > polls) { *finished = 1; break; }
        } else if (started) {
            ULONG st = mhi_get_status(b, h);
            tail = 0;
            if (st == MHIF_OUT_OF_DATA || st == MHIF_STOPPED) {
                if (eof) {
                    if (++dry > 25) { *finished = 1; break; }
                } else if (++dry > 2) {
                    /* ran dry mid-track (slow stream): start it again */
                    mhi_stop(b, h);
                    for (i = 0; i < MHI_NBUF; i++) seq[i] = 0;
                    queued = 0;
                    started = 0;
                    dry = 0;
                }
            } else
                dry = 0;
        }

        /* visualiser: which part of the stream is playing now? The driver
           has taken `done` bytes; about LAG of them are still in its own
           buffer. Between those steps, run a clock at the stream's rate. */
        if (spec && started) {
            #define LAG ((ULONG)MHI_BUFSZ)
            struct DateStamp ds;
            ULONG now, rate, est, lo, hi;
            DateStamp(&ds);
            now = (ULONG)ds.ds_Minute * 3000 + ds.ds_Tick;    /* 1/50 s, wraps daily */
            rate = (pl->src.seekable && pl->src.mi.duration_ms)
                 ? (ULONG)((unsigned long long)pl->src.mi.bytes * 1000 / pl->src.mi.duration_ms)
                 : (ps->bitrate ? ps->bitrate * 125 : 16000);
            if (!clock_run || now < clock_ticks) {
                clock_ticks = now;
                clock_pos = done > LAG ? (ULONG)done - LAG : 0;
                clock_run = 1;
            }
            est = clock_pos + (now - clock_ticks) * rate / 50;
            hi = (ULONG)done;
            lo = done > 2 * LAG ? (ULONG)done - 2 * LAG : 0;
            if (est > hi || est < lo) {                     /* drifted: start again from here */
                clock_ticks = now;
                clock_pos = est = est > hi ? hi : lo;
            }
            if (est != shown_pos && mp3spec_get(spec, est, lgb)) {
                shown_pos = est;
                ObtainSemaphore(&ps->lock);
                memcpy(ps->mhi_lg, lgb, MSPEC_BINS);
                ps->mhi_seq++;
                ReleaseSemaphore(&ps->lock);
            }
            #undef LAG
        }

        if (!busy) {
            /* nothing to do: sleep until a command, the driver, or 1/25 s */
            SetSignal(0, 1UL << sig);
            src_pump(&pl->src);
            if (pl->src.is_net) ps->net_kb = src_buffered(&pl->src) / 1024;
            if (!(SetSignal(0, 0) & CMD_SIGS)) Delay(2);
        }
    }

out:
    if (mdev) p2a_watch(0);
    if (!h) {                           /* the decoder couldn't be had again */
        FreeSignal(sig);
        mp3spec_free(spec);
        for (i = 0; i < MHI_NBUF; i++) mhi_buf_free(bufs[i]);
        return result;
    }
    mhi_stop(b, h);
    /* a software interrupt the driver already caused may still run: give
       it a moment before the decoder's memory goes */
    Delay(3);
    if (mdev && MHI_NBUF <= 8 && !*failed) {
        /* keep it, with its buffers and signal, for the next track (not
           one that stopped answering: the next track gets a new one) */
        mhi_drain(b, h);
        pl->mhi_keep = h;
        pl->mhi_keep_sig = sig;
        for (i = 0; i < MHI_NBUF; i++) pl->mhi_keep_bufs[i] = bufs[i];
        mp3spec_free(spec);
        return result;
    }
    mhi_free_decoder(b, h);
    FreeSignal(sig);
    mp3spec_free(spec);
    for (i = 0; i < MHI_NBUF; i++) mhi_buf_free(bufs[i]);
    return result;
}

/* ---- PowerPC decoding ------------------------------------------------ */

/* Should this track be decoded on the PPC? Loads the module on first use. */
/* does the ZZ9000's ARM decode? When it is chosen, and with Auto where
   aar.library is installed and zz9k.library can take streams (looked for
   once: a ZZ9000 doesn't come and go) */
static BOOL want_zz9k(struct Player *pl)
{
    int pref = pl->ps->decoder_pref;
    if (pref == DEC_ZZ9K) return TRUE;
#if defined(__mc68000__) && !defined(__AROS__)
    if (pref == DEC_AUTO) {
        static int found = -1;
        if (found < 0) {
            struct Library *aar = OpenLibrary((STRPTR)"aar.library", 0);
            found = 0;
            if (aar) {
                char why[64], l[128];
                CloseLibrary(aar);
                why[0] = 0;
                found = zz_open(why) ? 1 : 0;
                strcpy(l, found ? "Auto: aar.library is there, the ZZ9000 decodes" : "Auto: aar.library is there, but ");
                if (!found) strncat(l, why, 63);
                aw_log(l, pl);
            }
        }
        return found ? TRUE : FALSE;
    }
#endif
    return FALSE;
}

static BOOL want_ppc(struct Player *pl)
{
    int pref = pl->ps->decoder_pref;
#ifdef AW_NO_PPC
    (void)pref;
    return FALSE;
#endif
    if (pref == DEC_68K) return FALSE;
    if (!pl->ppc && !pl->ppc_tried) {
        pl->ppc_tried = TRUE;
        pl->ppc = ppcdec_open(pl->ppc_error);
    }
    if (!pl->ppc && pref == DEC_PPC) {
        char msg[AW_STR];
        aw_strlcpy(msg, "PPC: ", AW_STR);
        strncat(msg, pl->ppc_error, AW_STR - 6);
        strncat(msg, " - using 68k", AW_STR - strlen(msg) - 1);
        set_state(pl, PS_CONNECTING, msg);
    }
    return pl->ppc != NULL;
}

/* Decodes the whole track on the PowerPC. Returns a command like play(),
   sets *finished at the end of the track, *failed after an error (the
   error state is already set). */
static int run_ppc(struct Player *pl, int *finished, int *failed)
{
    struct PlayerShared *ps = pl->ps;
    struct PPCDecoder *d = pl->ppc;
    LONG staged = 0, off = 0, st;
    int eof = 0, started = 0, c;
    ULONG t_win = pl_eclock(), t_b;
    ULONG tb_busy = 0, tb_first = 0, tb_last = 0;    /* PowerPC timebase ticks */
    int tb_have = 0;

    ps->dec_pct = 0;
    if (ppcdec_reset(d) != AWPPC_OK) {
        set_state(pl, PS_ERROR, "PPC decoder failed");
        *failed = 1;
        return PC_NONE;
    }

    for (;;) {
        aw_player_beat++;
        if (SetSignal(0, 0) & CMD_SIGS) {
            c = take_cmd(pl);
            if (c == PC_PAUSE && pl->src.is_net) c = PC_STOP;
            c = handle_cmd_playing(pl, c);
            if (c == PC_SEEK) {
                if (do_seek(pl)) {
                    if (ppcdec_reset(d) != AWPPC_OK) {
                        set_state(pl, PS_ERROR, "PPC decoder failed");
                        *failed = 1;
                        return PC_NONE;
                    }
                    staged = off = 0;
                    eof = 0;
                }
                c = 0;
            }
            if (c) return (c == PC_STOP) ? PC_NONE : c;
        }

        if (off >= staged && !eof) {
            LONG n = src_read(&pl->src, d->staging, PPC_STAGING, CMD_SIGS);
            update_info(pl);
            if (n == SRC_INTR) continue;
            if (n == SRC_ERR) {
                ahi_drain(pl);
                set_state(pl, PS_ERROR, pl->src.error);
                *failed = 1;
                return PC_NONE;
            }
            if (n == 0) eof = 1;
            staged = n > 0 ? n : 0;
            off = 0;
        }

        st = ppcdec_decode(d, d->staging + off, staged - off, eof,
                           pl->buf[pl->cur] + pl->fill * 2, pl->afr - pl->fill);
        /* how busy the PowerPC is: its own clock while decoding, against
           its clock over the last second */
        if (!tb_have) { tb_first = d->job->pad[4]; tb_have = 1; }
        tb_busy += d->job->pad[5] - d->job->pad[4];
        tb_last = d->job->pad[5];
        t_b = pl_eclock();
        if (t_b - t_win > pl_eclock_hz) {
            ULONG span = tb_last - tb_first;
            ULONG pm = span ? (ULONG)((unsigned long long)tb_busy * 1000 / span) : 0;
            if (pm > 1000) pm = 1000;
            ps->dec_pm = (UWORD)pm;
            ps->dec_pct = (UBYTE)(pm / 10);
            tb_busy = 0;
            tb_have = 0;
            t_win = t_b;
        }
        off += d->job->in_taken;

        if (d->job->out_frames) {
            if (!started || d->job->samplerate != pl->rate) {
                pl->rate = d->job->samplerate;
                ObtainSemaphore(&ps->lock);
                ps->samplerate = pl->rate;
                if (!pl->src.bitrate) ps->bitrate = d->job->bitrate / 1000;
                ReleaseSemaphore(&ps->lock);
                if (!started) set_state(pl, PS_PLAYING, NULL);
                started = 1;
            }
            pl->fill += d->job->out_frames;
            if (pl->fill >= pl->afr) ahi_send(pl);
        }

        if (st == AWPPC_DONE) {
            *finished = 1;
            return PC_NONE;
        }
        if (st < 0) {
            ahi_stop(pl);
            set_state(pl, PS_ERROR, st == AWPPC_ERR_DECODE ? "MP3 decoding error" : "PPC decoder failed");
            *failed = 1;
            return PC_NONE;
        }
    }
}

/* ---- 68k + DSP3210: libmad up to the subband samples, the DSP does the rest ---- */

#define DSP_NFR (DSPMP3_QUEUE + 1)      /* frames: the queued ones and the one being decoded */
struct DspFrames { mad_fixed_t sb[DSP_NFR][2][36][32]; };
static UBYTE dsp_sb_hi[DSP_NFR];            /* in each: the subbands from here on are 0 in all of it */

/* A decoded frame's subbands to where the DSP reads them. The frame is
   decoded in the 68k's own RAM: libmad reads back what it has written, and
   in Chip RAM each of those costs the time of a hundred instructions. Only
   the subbands that aren't silent go over (most MP3s have none above 16 kHz),
   and those that weren't the last time. most: 16 at half the rate, the DSP
   doesn't look at the others then */
static void dsp_send(struct DspFrames *df, int k, const struct mad_frame *f, int most)
{
    int nch = MAD_NCHANNELS(&f->header), ns = MAD_NSBSAMPLES(&f->header), ch, s, hi, n;
    for (hi = most; hi > 0; hi--) {
        mad_fixed_t any = 0;
        for (ch = 0; ch < nch; ch++)
            for (s = 0; s < ns; s++) any |= f->sbsample[ch][s][hi - 1];
        if (any) break;
    }
    n = hi > dsp_sb_hi[k] ? hi : dsp_sb_hi[k];
    if (n > most) n = most;
    if (n) for (ch = 0; ch < nch; ch++)
        for (s = 0; s < ns; s++) {
            volatile ULONG *d = (volatile ULONG *)df->sb[k][ch][s];
            const ULONG *q = (const ULONG *)f->sbsample[ch][s];
            int i = n;
            do *d++ = *q++; while (--i);
        }
    dsp_sb_hi[k] = nch == 2 && ns == 36 && most == 32 ? hi : 32;      /* (the rest of it wasn't written) */
}

/* libmad stops after the stereo processing and hands the granule here
   (libmad/layer3.c): into the frame's xr block for the DSP */
static struct Task *xr_task;
static ULONG *volatile xr_cur;
static UBYTE xr_used, xr_half;

static int dsp_xr_hook(unsigned int gr, unsigned int ch, mad_fixed_t const xr[576],
                       unsigned int bt_lo, unsigned int bt_hi,
                       unsigned int alias, unsigned int sblimit);

/* copies to and from the DSP's buffers. Not CopyMemQuick: with a 68060
   exec's CopyMemQuick moves 16 bytes at a time with MOVE16, a burst that
   the A3000's own RAM and Chip RAM can't do (no burst mode: the access
   fault in T:AmiWave.log, and hangs) */
static BOOL burst_ok(const void *p, ULONG bytes)
{
    ULONG a = (ULONG)p, b = a + bytes;
    if (a < 0x00200000UL) return FALSE;                         /* Chip RAM */
    if (b > 0x07000000UL && a < 0x08000000UL) return FALSE;     /* the A3000's own RAM */
    return TRUE;                                                /* the CPU card's */
}

static void dsp_copy(ULONG *d, const ULONG *s, ULONG bytes)
{
    ULONG n = bytes >> 4;
    if (burst_ok(d, bytes) && burst_ok(s, bytes)) {             /* both in RAM that bursts */
        CopyMemQuick((APTR)s, d, bytes);
        return;
    }
    while (n--) { d[0] = s[0]; d[1] = s[1]; d[2] = s[2]; d[3] = s[3]; d += 4; s += 4; }
    for (n = (bytes >> 2) & 3; n; n--) *d++ = *s++;
}

static int dsp_xr_hook(unsigned int gr, unsigned int ch, mad_fixed_t const xr[576],
                       unsigned int bt_lo, unsigned int bt_hi,
                       unsigned int alias, unsigned int sblimit)
{
    ULONG *b = xr_cur, *h;
    if (!b || gr > 1 || ch > 1 || FindTask(NULL) != xr_task) return 0;  /* the spectrum's decoder */
    h = b + (gr * 2 + ch) * 4;
    if (xr_half) {                  /* half the rate: subbands 0-15 only */
        if (sblimit > 16) sblimit = 16;
        if (alias > 16) alias = 16;
    }
    h[0] = bt_lo; h[1] = bt_hi; h[2] = alias; h[3] = sblimit;
    /* (it doesn't look at the subbands from sblimit on) */
    dsp_copy(b + 16 + (gr * 2 + ch) * 576, (const ULONG *)xr, (sblimit < 32 ? sblimit : 32) * 18 * 4);
    xr_used = 1;
    return 1;
}

static void dsp_frames_init(void) { memset(dsp_sb_hi, 32, sizeof(dsp_sb_hi)); }

/* the oldest finished job (waiting for it with wait) into the AHI buffers */
static int dsp_output(struct Player *pl, int wait)
{
    int nslots, ndirect;
    ULONG n;
    const WORD *p = dspmp3_result(wait, &nslots, &ndirect);
    if (!p) {
        if (wait && dspmp3_pending()) pl->dsp_stalled = TRUE;
        return 0;
    }
    pl->dsp_ahead -= nslots * pl->dsp_sps;
    if (ndirect) {                              /* already in place */
        pl->fill += ndirect * pl->dsp_sps;
        if (pl->fill >= pl->afr) ahi_send(pl);
    }
    for (n = (nslots - ndirect) * pl->dsp_sps; n; ) {    /* the rest: copied */
        ULONG k = pl->afr - pl->fill;
        if (k > n) k = n;
        dsp_copy((ULONG *)(pl->buf[pl->cur] + pl->fill * 2), (const ULONG *)p, k * 4);
        p += k * 2;
        n -= k;
        pl->fill += k;
        if (pl->fill == pl->afr) ahi_send(pl);
    }
    dspmp3_release();
    return 1;
}

/* back to the synthesis only, with the overlap handed to libmad */
static void dsp_xr_stop(struct Player *pl, struct Decoder *d)
{
    while (dspmp3_pending())
        if (!dsp_output(pl, 1)) break;
    aw_l3_xr_out = NULL;
    pl->ps->dsp_imdct = 0;
    if (!d->frame.overlap) d->frame.overlap = aw_mad_calloc(1, sizeof(*d->frame.overlap));   /* freed by libmad */
    dspmp3_xr_stop((LONG *)d->frame.overlap);
    xr_gaps = 0;
    ObtainSemaphore(&pl->ps->lock);
    aw_strlcpy(pl->ps->message, "DSP too slow for the IMDCT as well: it does the synthesis only", AW_STR);
    ReleaseSemaphore(&pl->ps->lock);
}

/* the DSP stopped answering (or died) in the middle of a track: no more
   waiting on it. Halt it, hand its overlap to libmad and go on decoding on
   the 68k from the next frame, at the file's own rate; the frames it held
   (a tenth of a second or so) are lost */
static void dsp_giveup(struct Player *pl, struct DspFrames **pdf, struct Decoder *d)
{
    struct DspFrames *df = *pdf;
    int phase_a = aw_l3_xr_out != NULL;
    while (dsp_output(pl, 0)) ;                 /* whatever did finish */
    aw_l3_xr_out = NULL;
    pl->ps->dsp_imdct = 0;
    xr_cur = NULL;
    if (phase_a) {                              /* (else libmad has it) */
        if (!d->frame.overlap) d->frame.overlap = aw_mad_calloc(1, sizeof(*d->frame.overlap));   /* freed by libmad */
        if (d->frame.overlap) dspmp3_overlap_out((LONG *)d->frame.overlap);
    }
    dspmp3_abandon();
    dspmp3_close();
    pl->dsp_direct = FALSE;
    pl->dsp_ahead = 0;
    pl->dsp_stalled = FALSE;
    dspmp3_free(df);
    *pdf = NULL;
    pl->ps->dsp_want = 0;               /* others may have it */
    if (++pl->dsp_fails >= 3) dsp_gave_up(pl, 2);
    ObtainSemaphore(&pl->ps->lock);
    aw_strlcpy(pl->ps->decoder, AW_CPU, sizeof(pl->ps->decoder));
    aw_strlcpy(pl->ps->message, "The DSP3210 stopped answering: 68k decoding from here", AW_STR);
    ReleaseSemaphore(&pl->ps->lock);
    notify(pl);
}


/* ---- mpega.library: Stephane Tavenard's MPEG audio decoder (68k) ------- */
#ifdef __mc68000__
#include <utility/hooks.h>

typedef struct MPEGA_ACCESS {
    LONG func;
    union {
        struct { char *stream_name; LONG buffer_size; LONG stream_size; } open;
        struct { void *buffer; LONG num_bytes; } read;
        struct { LONG abs_byte_seek_pos; } seek;
    } data;
} MPEGA_ACCESS;
typedef struct { WORD freq_div, quality; LONG freq_max; } MPEGA_OUTPUT;
typedef struct { WORD force_mono; MPEGA_OUTPUT mono, stereo; } MPEGA_LAYER;
typedef struct {
    struct Hook *bs_access;
    MPEGA_LAYER layer_1_2, layer_3;
    WORD check_mpeg;
    LONG stream_buffer_size;
} MPEGA_CTRL;
typedef struct {
    WORD norm, layer, mode, bitrate;
    LONG frequency;
    WORD channels;
    ULONG ms_duration;
    WORD private_bit, copyright, original, dec_channels, dec_quality;
    LONG dec_frequency;
    void *handle;
} MPEGA_STREAM;
#define MPEGA_BSFUNC_OPEN  0
#define MPEGA_BSFUNC_CLOSE 1
#define MPEGA_BSFUNC_READ  2
#define MPEGA_BSFUNC_SEEK  3
#define MPEGA_QUALITY_HIGH 2
#define MPEGA_ERR_EOF      (-1)
#define MPEGA_ERR_BADFRAME (-2)

static struct Library *MPEGABase;

static MPEGA_STREAM *MPEGA_open(char *name, MPEGA_CTRL *ctrl)
{
    register MPEGA_STREAM *d0 __asm("d0");
    register struct Library *a6 __asm("a6") = MPEGABase;
    register char *a0 __asm("a0") = name;
    register MPEGA_CTRL *a1 __asm("a1") = ctrl;
    __asm volatile ("jsr a6@(-30:W)" : "=r"(d0), "+r"(a0), "+r"(a1) : "r"(a6) : "d1", "cc", "memory");
    return d0;
}
static void MPEGA_close(MPEGA_STREAM *m)
{
    register struct Library *a6 __asm("a6") = MPEGABase;
    register MPEGA_STREAM *a0 __asm("a0") = m;
    __asm volatile ("jsr a6@(-36:W)" : "+r"(a0) : "r"(a6) : "d0", "d1", "a1", "cc", "memory");
}
static LONG MPEGA_decode_frame(MPEGA_STREAM *m, WORD *pcm[2])
{
    register LONG d0 __asm("d0");
    register struct Library *a6 __asm("a6") = MPEGABase;
    register MPEGA_STREAM *a0 __asm("a0") = m;
    register WORD **a1 __asm("a1") = pcm;
    __asm volatile ("jsr a6@(-42:W)" : "=r"(d0), "+r"(a0), "+r"(a1) : "r"(a6) : "d1", "cc", "memory");
    return d0;
}

static LONG MPEGA_seek(MPEGA_STREAM *m, ULONG ms_pos)
{
    register ULONG d0 __asm("d0") = ms_pos;
    register struct Library *a6 __asm("a6") = MPEGABase;
    register MPEGA_STREAM *a0 __asm("a0") = m;
    __asm volatile ("jsr a6@(-48:W)" : "+r"(d0), "+r"(a0) : "r"(a6) : "d1", "a1", "cc", "memory");
    return (LONG)d0;
}

/* 0 played, failed = 1 error, failed = 2 mpega couldn't take it (the 68k plays it) */
static int run_mpega(struct Player *pl, int *finished, int *failed)
{
    static WORD pcm0[1152], pcm1[1152];
    struct PlayerShared *ps = pl->ps;
    MPEGA_CTRL ctrl;
    MPEGA_STREAM *ms;
    WORD *pcm[2];
    ULONG t_a, t_b, t_win = pl_eclock(), acc = 0;
    int result = PC_NONE, started = 0, c, bad = 0;
    LONG n, i;

    *finished = *failed = 0;
    if (!MPEGABase) MPEGABase = OpenLibrary((STRPTR)"mpega.library", 2);
    /* mpega.library reads local files itself (as other players use it);
       streams stay with libmad */
    if (!MPEGABase || pl->src.is_net) { *failed = 2; return PC_NONE; }
    memset(&ctrl, 0, sizeof(ctrl));
    ctrl.bs_access = NULL;                  /* the library's own file reading */
    ctrl.check_mpeg = 0;
    ctrl.stream_buffer_size = 32768;        /* as Stephane's MPEGA_demo */
    ctrl.layer_1_2.mono.freq_div = ctrl.layer_1_2.stereo.freq_div = 1;
    ctrl.layer_3.mono.freq_div = ctrl.layer_3.stereo.freq_div = 1;
    ctrl.layer_1_2.mono.quality = ctrl.layer_1_2.stereo.quality = MPEGA_QUALITY_HIGH;
    ctrl.layer_3.mono.quality = ctrl.layer_3.stereo.quality = MPEGA_QUALITY_HIGH;
    ctrl.layer_1_2.mono.freq_max = ctrl.layer_1_2.stereo.freq_max = 48000;
    ctrl.layer_3.mono.freq_max = ctrl.layer_3.stereo.freq_max = 48000;
    ms = MPEGA_open((char *)pl->url, &ctrl);
    if (!ms) { *failed = 2; return PC_NONE; }
    {   /* what mpega.library says about the stream, on the status line */
        char m[AW_STR];
        sprintf(m, "mpega: layer %d, %ld Hz, %d ch, %d kbps -> %ld Hz, %d ch",
                ms->layer, (long)ms->frequency, ms->channels, ms->bitrate,
                (long)ms->dec_frequency, ms->dec_channels);
        ObtainSemaphore(&ps->lock);
        aw_strlcpy(ps->message, m, AW_STR);
        ReleaseSemaphore(&ps->lock);
        notify(pl);
    }
    ObtainSemaphore(&ps->lock);
    aw_strlcpy(ps->decoder, "mpega", sizeof(ps->decoder));
    ReleaseSemaphore(&ps->lock);
    pcm[0] = pcm0; pcm[1] = pcm1;

    for (;;) {
        aw_player_beat++;
        if (SetSignal(0, 0) & CMD_SIGS) {
            c = take_cmd(pl);
            if (c == PC_PAUSE && pl->src.is_net) c = PC_STOP;
            c = handle_cmd_playing(pl, c);
            if (c == PC_SEEK) {
                if (pl->src.seekable && pl->src.mi.duration_ms) {
                    ULONG to = (ULONG)((unsigned long long)pl->src.mi.duration_ms * pl->seek_pm / 1000);
                    ahi_stop(pl);
                    if (MPEGA_seek(ms, to) == 0) seek_done(pl, to);
                }
                c = 0;
            }
            if (c) { result = (c == PC_STOP) ? PC_NONE : c; break; }
        }
        t_a = pl_eclock();
        n = MPEGA_decode_frame(ms, pcm);
        t_b = pl_eclock();
        acc += t_b - t_a;
        update_info(pl);
        if (t_b - t_win > pl_eclock_hz) {
            ps->dec_pct = (UBYTE)((unsigned long long)acc * 100 / (t_b - t_win));
            ps->synth_pct = 0;
            acc = 0;
            t_win = t_b;
        }
        if (n == MPEGA_ERR_BADFRAME) { if (++bad > 200) break; continue; }
        if (n < 0) { if (n == MPEGA_ERR_EOF) *finished = 1; break; }
        bad = 0;
        if (n == 0) continue;
        /* never hand AHI anything odd: show what mpega.library reported */
        if (n > 1152 || ms->dec_frequency < 8000 || ms->dec_frequency > 48000 ||
            (ms->dec_channels != 1 && ms->dec_channels != 2)) {
            char m[AW_STR];
            sprintf(m, "mpega: odd values (%ld samples, %ld Hz, %d ch, layer %d)",
                    (long)n, (long)ms->dec_frequency, ms->dec_channels, ms->layer);
            set_state(pl, PS_ERROR, m);
            *failed = 1;
            break;
        }
        if (!started || (ULONG)ms->dec_frequency != pl->rate) {
            if (pl->fill) ahi_send(pl);
            pl->rate = ms->dec_frequency;
            ObtainSemaphore(&ps->lock);
            ps->samplerate = pl->rate;
            if (!pl->src.bitrate) ps->bitrate = ms->bitrate;
            ReleaseSemaphore(&ps->lock);
            if (!started) set_state(pl, PS_PLAYING, NULL);
            started = 1;
        }
        for (i = 0; i < n; i++) {
            WORD *o = pl->buf[pl->cur] + pl->fill * 2;
            o[0] = pcm0[i];
            o[1] = ms->dec_channels == 2 ? pcm1[i] : pcm0[i];
            if (++pl->fill == pl->afr) ahi_send(pl);
        }
    }
    MPEGA_close(ms);
    if (!started && !*finished && result == PC_NONE) *failed = 2;
    return result;
}
#endif

/* Plays pl->url. Returns the next command (PC_NONE when the track ended
   or failed, PC_PLAY / PC_QUIT if one arrived). */

/* ---- the graphic equaliser for libmad ----------------------------- */
extern mad_fixed_t const *volatile aw_eq_gain;   /* layer3.c */
static mad_fixed_t eq_tab[576 + 32];
static ULONG eq_tab_seq = ~0UL, eq_tab_rate;

/* 10^(dB/20) in mad's fixed point, -24 .. +18 dB */
static const LONG eq_db[43] = {
    16937132,19003775,21322586,23924335,26843546,30118954,33794022,37917516,42544153,47735324,53559915,
    60095213,67427938,75655391,84886745,95244494,106866080,119905714,134536424,150952350,169371322,
    190037749,213225862,239243352,268435456,301189535,337940217,379175160,425441527,477353244,535599149,
    600952130,674279380,756553907,848867446,952444939,1068660799,1199057137,1345364236,1509523501,
    1693713225,1900377495,2132258619
};
static const UWORD eq_fc[10] = { 60, 170, 310, 600, 1000, 3000, 6000, 12000, 14000, 16000 };

/* log2(x) in 1/256 (a straight line between the powers of two is
   close enough for where between two bands a line falls) */
static LONG ilog2q8(ULONG x)
{
    int n = 0;
    if (!x) return 0;
    while ((x >> n) > 1) n++;
    return ((LONG)n << 8) + (LONG)(n >= 8 ? (x >> (n - 8)) & 255 : (x << (8 - n)) & 255);
}

/* the level is turned down by the largest boost, so the curve never
   lifts anything above full scale (where it would clip: clicks) */
static int eq_headroom;

/* the gain at f Hz, from the bands and the preamp (dB in 1/16) */
static mad_fixed_t eq_gain_at(struct PlayerShared *ps, ULONG f)
{
    LONG db16, lf = ilog2q8(f), q;
    int k;
    if (f <= eq_fc[0]) db16 = ps->eq_band[0] * 16;
    else if (f >= eq_fc[9]) db16 = ps->eq_band[9] * 16;
    else {
        for (k = 0; k < 9 && f > eq_fc[k + 1]; k++) ;
        {
            LONG la = ilog2q8(eq_fc[k]), lb = ilog2q8(eq_fc[k + 1]);
            LONG t = lb > la ? ((lf - la) << 8) / (lb - la) : 0;      /* 0..256 */
            db16 = (ps->eq_band[k] * 16 * (256 - t) + ps->eq_band[k + 1] * 16 * t) >> 8;
        }
    }
    db16 += ps->eq_pre * 16 - eq_headroom * 16;
    if (db16 < -24 * 16) db16 = -24 * 16;
    if (db16 > 18 * 16) db16 = 18 * 16;
    q = db16 + 24 * 16;
    k = (int)(q >> 4);
    if (k >= 42) return eq_db[42];
    return eq_db[k] + (mad_fixed_t)(((eq_db[k + 1] - eq_db[k]) >> 4) * (q & 15));
}

/* rebuilds the gains when the settings or the sample rate change */
static void eq_refresh(struct PlayerShared *ps, ULONG rate)
{
    int i, flat;
    if (ps->eq_seq == eq_tab_seq && rate == eq_tab_rate) return;
    eq_tab_seq = ps->eq_seq;
    eq_tab_rate = rate;
    flat = 1;
    if (ps->eq_on) {
        flat = ps->eq_pre == 0;
        for (i = 0; i < 10 && flat; i++) if (ps->eq_band[i]) flat = 0;
    }
    if (flat) { aw_eq_gain = NULL; return; }
    aw_eq_gain = NULL;              /* while the table changes */
    eq_headroom = 0;
    for (i = 0; i < 10; i++) if (ps->eq_band[i] + ps->eq_pre > eq_headroom) eq_headroom = ps->eq_band[i] + ps->eq_pre;
    for (i = 0; i < 576; i++) eq_tab[i] = eq_gain_at(ps, (ULONG)((2 * i + 1) * rate / 2304));
    for (i = 0; i < 32; i++) eq_tab[576 + i] = eq_gain_at(ps, (ULONG)((2 * i + 1) * rate / 128));
    aw_eq_gain = eq_tab;
}

/* may a radio stream that stopped be connected again? It must have been
   playing; after a minute of good playing the count starts over */
static int reconnect_ok(struct Player *pl, int started)
{
    if (!started) return 0;
    if (pl->ps->elapsed > 60) pl->retries = 0;
    if (pl->retries >= 5) { aw_log("reconnected 5 times: giving up", pl); return 0; }
    pl->retries++;
    aw_log("the stream broke off: connecting again", pl);
    pl->reconnect = 1;
    set_state(pl, PS_CONNECTING, "Reconnecting...");
    return 1;
}

/* the same for the decoders that play a stream in a loop of their own */
static int stream_again(struct Player *pl, int finished)
{
    if (!pl->src.is_net || (!finished && pl->ps->state != PS_ERROR)) return 0;
    return reconnect_ok(pl, pl->ps->elapsed > 0);
}

/* connecting again didn't work: once more in 3 seconds, 5 times in all */
static int reconnect_later(struct Player *pl)
{
    int t;
    if (pl->retries >= 5) { aw_log("reconnected 5 times: giving up", pl); return 0; }
    pl->retries++;
    pl->reconnect = 1;
    set_state(pl, PS_CONNECTING, "Reconnecting...");
    for (t = 0; t < 30 && !(SetSignal(0, 0) & CMD_SIGS); t++) Delay(5);
    return 1;
}

/* a stream stopped by hand, perhaps because something was wrong: how things
   stood. Sound that went round and round while AHI gave its buffers back in
   time is the card's own doing, and can only be told apart by this */
static void stream_note(struct Player *pl)
{
    char l[200];
    ULONG hz = pl_eclock_hz / 1000 ? pl_eclock_hz / 1000 : 1, ints = 0, on = 0;
    int i;
#ifdef Z_INT_STATUS
    volatile UBYTE *regs = z3660_regs();
    if (regs) ints = *(volatile ULONG *)(regs + Z_INT_STATUS) & 7;
#endif
    for (i = 0; i < NBUF_MAX; i++) if (pl->pending[i]) on++;
    sprintf(l, "stopped by hand: AHI gave a buffer back %lu ms ago and has %lu, %ld KB of the stream waiting, "
               "%lu sound gaps, card interrupts %lu",
            (unsigned long)((pl_eclock() - pl->back_t) / hz), (unsigned long)on, (long)(src_buffered(&pl->src) / 1024),
            (unsigned long)pl->ps->ahi_dry, (unsigned long)ints);
    aw_log(l, pl);
}

/* what to do now: a command that came while waiting, else play again */
static int retry_cmd(struct Player *pl)
{
    int c = SetSignal(0, 0) & CMD_SIGS ? take_cmd(pl) : PC_NONE;
    if (c == PC_STOP) { pl->reconnect = 0; set_state(pl, PS_STOPPED, NULL); return PC_NONE; }
    if (c == PC_PLAY) pl->reconnect = 0;            /* another station */
    return c == PC_QUIT ? c : PC_PLAY;
}

static int play(struct Player *pl)
{
    ULONG t_a = 0, t_b, t_c, t_s, t_win = pl_eclock(), acc_dec = 0, acc_syn = 0;
    struct PlayerShared *ps = pl->ps;
    struct Decoder *d = pl->dec;
    int r, result = PC_NONE, eof = 0, started = 0, finished = 0, mad_used = 0;
    ULONG net_tick = 0;
    int again;                              /* this is a stream being connected again */
    struct DspFrames *df = NULL;            /* with the DSP3210 doing the synthesis */
    struct mad_frame *fp = &d->frame;
    ULONG dsub = 0;
    int dec_bad;

    /* a station the user started: a fresh count of reconnections */
    if (!pl->reconnect) pl->retries = 0;
    again = pl->reconnect;
    pl->reconnect = 0;

    ObtainSemaphore(&ps->lock);
    ps->samplerate = 0;
    ps->bitrate = 0;
    ps->elapsed = 0;
    ps->elapsed_ms = 0;
    ps->duration = 0;
    ps->seekable = 0;
    ps->finished = 0;
    ps->ahi_dry = 0;
    ps->ahi_restarts = 0;
    ps->mp3_err = 0;
    ps->net_kb = 0;
    ps->is_stream = (strncmp(pl->url, "http", 4) == 0);
    ReleaseSemaphore(&ps->lock);

    if (ps->decoder_pref != DEC_MHI && !ahi_ensure(pl)) {
        set_state(pl, PS_ERROR, "ahi.device not found - please install AHI");
        return PC_NONE;
    }
    paula_look();
    pl->paula_band = FALSE;

    set_state(pl, PS_CONNECTING, ps->is_stream ? "Connecting..." : NULL);
    if (ps->is_stream) {
        char l[200];
        sprintf(l, "connecting to %.150s", pl->url);
        aw_log(l, pl);
    }
    g_pl = pl;
    src_progress = connect_note;
    src_other_codecs = want_zz9k(pl);
    r = src_open(&pl->src, pl->url, CMD_SIGS);
    if (r == SRC_INTR) {
        src_close(&pl->src);
        return take_cmd(pl);
    }
    if (r != 0) {
        set_state(pl, PS_ERROR, pl->src.error);
        src_close(&pl->src);
        if (again && reconnect_later(pl)) return retry_cmd(pl);
        return PC_NONE;
    }
    update_info(pl);
    ObtainSemaphore(&ps->lock);
    ps->seekable = pl->src.seekable;
    ps->duration = pl->src.seekable ? (pl->src.mi.duration_ms + 500) / 1000 : 0;
    ReleaseSemaphore(&ps->lock);

    /* streams: fill the buffer before starting */
    if (pl->src.is_net) {
        set_state(pl, PS_BUFFERING, "Buffering...");
        for (;;) {
            LONG b = src_prefill(&pl->src, CMD_SIGS);
            int c;
            update_info(pl);
            if (b == SRC_INTR || (SetSignal(0, 0) & CMD_SIGS)) {
                c = take_cmd(pl);
                if (c == PC_PLAY || c == PC_QUIT || c == PC_STOP) {
                    src_close(&pl->src);
                    return c == PC_STOP ? PC_NONE : c;
                }
            }
            if (b == SRC_ERR) {
                set_state(pl, PS_ERROR, pl->src.error);
                src_close(&pl->src);
                if (again && reconnect_later(pl)) return retry_cmd(pl);
                return PC_NONE;
            }
            if (pl->src.eof || b >= PREBUFFER) break;
            {
                char msg[32] = "Buffering ";
                LONG pct = b * 100 / PREBUFFER;
                int k = strlen(msg);
                if (pct >= 10) msg[k++] = '0' + pct / 10;
                msg[k++] = '0' + pct % 10;
                msg[k++] = '%';
                msg[k] = 0;
                set_state(pl, PS_BUFFERING, msg);
            }
        }
    }

    pl->cur = 0;
    pl->fill = 0;
    pl->played = 0;
    pl->played_rate = 0;
    {   /* how many buffers to queue (only while none is queued) */
        int i, busy = 0;
        for (i = 0; i < NBUF_MAX; i++) busy |= pl->pending[i];
        if (!busy) {
            pl->nb = pl->src.is_net ? NBUF_NET : NBUF_FILE;
            pl->afr = pl->src.is_net ? FRAMES_NET : FRAMES_FILE;
        } else if (pl->nb < 2) pl->nb = NBUF_FILE;
        if (!pl->afr) pl->afr = FRAMES_FILE;
    }
    pl->rate = 0;

    if (ps->decoder_pref != DEC_MHI) mhi_release(pl);
    if (ps->decoder_pref == DEC_MHI) {
        if ((ps->dsp_off & 1) && mhi_drives_dsp(ps->mhi_driver))
            mhi_fail = 2;               /* (its note stays) */
        else if (want_mhi(pl)) {
            int failed = 0;
            mhi_fail = 0;
            /* Let go of AHI first: a card's MHI driver and its AHI driver
               share the same audio hardware and interrupt (the Z3660 does),
               and both at once give static or lock up. */
            ahi_stop(pl);
            ahi_close(pl);
            result = run_mhi(pl, &finished, &failed);
            mhi_fail = failed;
            if (failed == 2 && mhi_drives_dsp(ps->mhi_driver)) dsp_gave_up(pl, 1);
            if (!failed && result == PC_NONE && stream_again(pl, finished)) result = PC_PLAY;
            else if (!failed && ps->state == PS_ERROR) {        /* (its message stays) */
                src_close(&pl->src);
                return result;
            }
            if (!failed && result == PC_PLAY) {
                src_close(&pl->src);
                return result;
            }
            if (!failed) {
                ObtainSemaphore(&ps->lock);
                ps->state = PS_STOPPED;
                ps->message[0] = 0;
                ps->finished = finished;
                ReleaseSemaphore(&ps->lock);
                notify(pl);
                src_close(&pl->src);
                return result;
            }
        }
        /* no driver (or it refused): software decoding, if AHI is there.
           mhimdev is closed, library and all: the DSP is free for DSP Fractal
           and DSP Galaxy until the next track, which starts it afresh */
        if (mhi_drives_dsp(ps->mhi_driver)) {
            mhi_release(pl);
            if (pl->mhi_base) { CloseLibrary(pl->mhi_base); pl->mhi_base = NULL; }
        }
        ps->dsp_want = 0;
        if (!ahi_ensure(pl)) {
            set_state(pl, PS_ERROR, "MHI driver didn't open, and no AHI");
            src_close(&pl->src);
            return PC_NONE;
        }
        ObtainSemaphore(&ps->lock);
        aw_strlcpy(ps->message, mhi_fail == 2 ? "dsp3210mpeg doesn't work: 68k. Choose the decoder again to retry" : "MHI driver didn't open", AW_STR);
        ReleaseSemaphore(&ps->lock);
    }

    if (want_zz9k(pl)) {
        int failed = 0;
        ps->mhi_note[0] = 0;
        result = run_zz9k(pl, &finished, &failed);
        if (failed != 2) {
            if (failed) {
                if (result == PC_NONE && stream_again(pl, 0)) result = PC_PLAY;
                ahi_stop(pl);
                src_close(&pl->src);
                return result;
            }
            started = ps->elapsed > 0;
            goto finish;
        }
        /* the card couldn't take it: the 68k plays it from the start */
        src_close(&pl->src);
        if (src_open(&pl->src, pl->url, CMD_SIGS) != 0) {
            set_state(pl, PS_ERROR, pl->src.error);
            src_close(&pl->src);
            return PC_NONE;
        }
        update_info(pl);
    }

#ifdef __mc68000__
    if (ps->decoder_pref == DEC_MPEGA) {
        int failed = 0;
        result = run_mpega(pl, &finished, &failed);
        if (failed == 1) { ahi_stop(pl); src_close(&pl->src); return result; }
        if (failed != 2) goto finish;
        /* mpega.library is missing or refused the stream: libmad plays it from the start */
        src_close(&pl->src);
        if (src_open(&pl->src, pl->url, CMD_SIGS) != 0) {
            set_state(pl, PS_ERROR, pl->src.error);
            src_close(&pl->src);
            return PC_NONE;
        }
        update_info(pl);
        ObtainSemaphore(&ps->lock);
        aw_strlcpy(ps->message, MPEGABase ? "mpega.library refused the stream" : "mpega.library not found", AW_STR);
        ReleaseSemaphore(&ps->lock);
    }
#endif
    if (want_ppc(pl)) {
        int failed = 0;
        ObtainSemaphore(&ps->lock);
        aw_strlcpy(ps->decoder, "PPC", sizeof(ps->decoder));
        ReleaseSemaphore(&ps->lock);
        result = run_ppc(pl, &finished, &failed);
        started = ps->elapsed > 0;
        if (failed) {
            if (result == PC_NONE && stream_again(pl, 0)) result = PC_PLAY;
            src_close(&pl->src);
            return result;
        }
        goto finish;
    }

    if (ps->decoder_pref == DEC_DSP && !(ps->dsp_off & 2)) {
        char err[128];
        err[0] = 0;
        CRASH_WHERE("68k+DSP: allocating its frames");
        df = dspmp3_alloc(sizeof(struct DspFrames));
        CRASH_WHERE("68k+DSP: opening the DSP");
        dsp_claim(ps);
        if (df && dspmp3_open(err, ps->dsp_half)) {
            char how[200];
            CRASH_WHERE("68k+DSP: setting up");
            dspmp3_describe(how, sizeof(how));
            aw_log(how, pl);
            {   /* where the 68k works: exec gives the RAM with the highest priority */
                ULONG a = (ULONG)d;
                sprintf(how, "the 68k decodes in %s RAM (%08lx)", a < 0x00200000UL ? "Chip" :
                        a >= 0x07000000UL && a < 0x08000000UL ? "the A3000's own" : "the accelerator's", (unsigned long)a);
                aw_log(how, pl);
            }
            pl->dsp_sps = dspmp3_slot_frames();
            xr_half = pl->dsp_sps == 16;
            dsp_frames_init();
            dspmp3_reset();
            xr_cur = NULL;
            xr_gaps = 0;
            xr_gap_t = pl_eclock();
            xr_calm_t = xr_gap_t + 3 * pl_eclock_hz;
            if (dspmp3_xr(0)) {
                xr_task = FindTask(NULL);
                aw_l3_xr_out = dsp_xr_hook;
                ps->dsp_imdct = 1;
            }
            pl->dsp_ahead = 0;
            pl->dsp_stalled = FALSE;
            {
                int i;
                pl->dsp_direct = 1;
                for (i = 0; i < pl->nb; i++)
                    if (!dspmp3_reachable(pl->buf[i], AUDIO_BYTES)) pl->dsp_direct = 0;
            }
#ifdef __mc68000__
            if (pl->dsp_direct) CacheClearE(pl->buf[pl->cur], AUDIO_BYTES, CACRF_ClearD);
#endif
            CRASH_WHERE("68k+DSP: decoding");
        } else {
            dspmp3_free(df);
            df = NULL;
            ps->dsp_want = 0;           /* the 68k does it all: others may have the DSP */
            if (!strncmp(err, "DSP did not", 11) && ++pl->dsp_fails >= 3) dsp_gave_up(pl, 2);
            if (!err[0]) aw_strlcpy(err, "Out of memory", sizeof(err));
            ObtainSemaphore(&ps->lock);
            aw_strlcpy(ps->message, err, AW_STR);
            ReleaseSemaphore(&ps->lock);
        }
    }
    ObtainSemaphore(&ps->lock);
    aw_strlcpy(ps->decoder, !df ? AW_CPU : pl->dsp_sps == 16 ? (pl->dsp_direct ? "68k+DSP half quality" : "68k+DSP half quality (copy)")
                            : (pl->dsp_direct ? "68k+DSP" : "68k+DSP (copy)"), sizeof(ps->decoder));
    ReleaseSemaphore(&ps->lock);
    mad_stream_init(&d->stream);
    mad_frame_init(&d->frame);
    mad_synth_init(&d->synth);
#ifdef AW_SYNTH060
    aw_synth_init(&d->syn);
#endif
    mad_used = 1;

    for (;;) {
        int c;
#ifdef AW_SYNTH060
        WORD *pcm = NULL;
#endif

        if (SetSignal(0, 0) & CMD_SIGS) {
            c = take_cmd(pl);
            if (c == PC_PAUSE && pl->src.is_net) c = PC_STOP;  /* live: no pause */
            if ((c == PC_STOP || c == PC_PLAY) && started && pl->src.is_net) stream_note(pl);
            c = handle_cmd_playing(pl, c);
            if (c == PC_SEEK) {
                if (do_seek(pl)) {
                    mad_synth_finish(&d->synth);
                    mad_frame_finish(&d->frame);
                    mad_stream_finish(&d->stream);
                    mad_stream_init(&d->stream);
                    mad_frame_init(&d->frame);
                    mad_synth_init(&d->synth);
#ifdef AW_SYNTH060
                    aw_synth_init(&d->syn);
#endif
                    if (df) {
                        dspmp3_reset();             /* drops what was queued */
                        xr_calm_t = pl_eclock() + 3 * pl_eclock_hz;
                        pl->dsp_ahead = 0;
                        dsp_frames_init();
                    }
                    eof = 0;
                }
                c = 0;
            }
            if (c) { result = (c == PC_STOP) ? PC_NONE : c; break; }
        }

        /* refill input */
        if (d->stream.buffer == NULL || d->stream.error == MAD_ERROR_BUFLEN) {
            LONG remain = 0, n;
            if (eof) { finished = 1; break; }
            if (d->stream.next_frame) {
                remain = d->stream.bufend - d->stream.next_frame;
                memmove(d->inbuf, d->stream.next_frame, remain);
            }
            aw_player_where = pl->src.is_net ? "reading the stream" : "reading the file";
            n = src_read(&pl->src, d->inbuf + remain, INBUF_SIZE - remain, CMD_SIGS);
            aw_player_where = NULL;
            update_info(pl);
            if (n == SRC_INTR) continue;            /* command check above */
            if (n == SRC_ERR) {
                ahi_drain(pl);
                set_state(pl, PS_ERROR, pl->src.error);
                result = PC_NONE;
                goto done_err;
            }
            if (n == 0) {
                memset(d->inbuf + remain, 0, MAD_BUFFER_GUARD);
                n = MAD_BUFFER_GUARD;
                eof = 1;
            }
            mad_stream_buffer(&d->stream, d->inbuf, remain + n);
            d->stream.error = MAD_ERROR_NONE;
        }

        t_a = pl_eclock();
        aw_player_beat++;
#ifdef Z_INT_STATUS
        if (pl->ahi_open) z3660_check(pl);
#endif
        if (pl->ahi_dead) {
            set_state(pl, PS_ERROR, "The sound output (AHI) stopped answering");
            goto done_err;
        }
        if (df && aw_l3_xr_out && xr_gaps >= 4) dsp_xr_stop(pl, d);
        if (df && (pl->dsp_stalled || dspmp3_dead())) dsp_giveup(pl, &df, d);
        if (df) {
            xr_used = 0;
            xr_cur = dspmp3_xr(dsub % DSP_NFR);
        }
        eq_refresh(ps, pl->rate ? pl->rate : 44100);
        dec_bad = mad_frame_decode(fp, &d->stream);
        xr_cur = NULL;
        if (dec_bad) {
            if (d->stream.error == MAD_ERROR_BUFLEN) continue;
            if (MAD_RECOVERABLE(d->stream.error)) { if (started) ps->mp3_err++; continue; }
            set_state(pl, PS_ERROR, "MP3 decoding error");
            ahi_stop(pl);
            goto done_err;
        }
        t_b = pl_eclock();      /* the decoding only: not the network or a rest below */
        /* radio: take in the network every few frames (~0.1 s), so data
           comes in a steady trickle rather than in bursts that keep the
           network card (and its driver) busy all at once */
        if (pl->src.is_net && (++net_tick & 3) == 0) src_pump(&pl->src);
        ahi_pace(pl);

        /* Paula too slow for the full rate: no treble it can't play, instead
           of hearing it folded down */
        pl->paula_band = pl->paula && !xr_used && paula_halves(fp->header.samplerate >> (df && pl->dsp_sps == 16));
        if (pl->paula_band && !df) {
            int ch, k, sb, ns = MAD_NSBSAMPLES(&fp->header);
            for (ch = 0; ch < MAD_NCHANNELS(&fp->header); ch++)
                for (k = 0; k < ns; k++)
                    for (sb = 16; sb < 32; sb++) fp->sbsample[ch][k][sb] = 0;
        }

        if (!started || (fp->header.samplerate >> (df && pl->dsp_sps == 16)) != pl->rate) {
            if (df) while (dsp_output(pl, 1)) ;     /* what's queued is at the old rate */
            if (pl->fill) ahi_send(pl);
            pl->rate = fp->header.samplerate >> (df && pl->dsp_sps == 16);
            ObtainSemaphore(&ps->lock);
            ps->samplerate = pl->rate;
            if (!pl->src.bitrate) ps->bitrate = fp->header.bitrate / 1000;
            ReleaseSemaphore(&ps->lock);
            if (!started) set_state(pl, PS_PLAYING, NULL);
            if (!started && ps->is_stream) { pl->back_t = pl_eclock(); aw_log("playing the stream", pl); }
            started = 1;
        }

        t_s = pl_eclock();
        if (df) {
            BOOL ok;
            /* to the DSP: room first (the oldest result out to AHI), then
               whatever has finished meanwhile */
            while (dspmp3_pending() >= DSPMP3_QUEUE)
                if (!dsp_output(pl, 1)) break;
            if (pl->dsp_stalled) { dsp_giveup(pl, &df, d); continue; }     /* this frame is lost */
            {
                int ns = MAD_NSBSAMPLES(&fp->header), nd = 0;
                WORD *dst = NULL;
                if (pl->dsp_direct) {
                    /* straight into the AHI buffer being filled: it has to
                       start there (the other one is playing) */
                    ULONG w;
                    while (pl->fill + pl->dsp_ahead >= pl->afr)
                        if (!dsp_output(pl, 1)) break;
                    w = pl->fill + pl->dsp_ahead;
                    if (w < pl->afr && !(w % pl->dsp_sps)) {
                        dst = pl->buf[pl->cur] + w * 2;
                        nd = (int)((pl->afr - w) / pl->dsp_sps);
                        if (nd > ns) nd = ns;
                    }
                }
                CRASH_WHERE("68k+DSP: handing a frame to the DSP");
                if (!xr_used) dsp_send(df, dsub % DSP_NFR, fp, pl->dsp_sps == 16 || pl->paula_band ? 16 : 32);
                else dsp_sb_hi[dsub % DSP_NFR] = 32;    /* the DSP's IMDCT writes there */
                ok = dspmp3_submit(df->sb[dsub % DSP_NFR], MAD_NCHANNELS(&fp->header), ns, dst, nd,
                                   xr_used ? dspmp3_xr(dsub % DSP_NFR) : NULL);
                if (ok) pl->dsp_ahead += ns * pl->dsp_sps;
            }
            if (!ok) { dsp_giveup(pl, &df, d); continue; }
            dsub++;
            CRASH_WHERE("68k+DSP: taking the DSP's sound");
            while (dsp_output(pl, 0)) ;
            CRASH_WHERE("68k+DSP: decoding");
        } else {
#ifdef AW_SYNTH060
            /* into the AHI buffer where there is room for all of it */
            ULONG n = 32 * MAD_NSBSAMPLES(&d->frame.header);
            pcm = pl->fill + n <= pl->afr ? pl->buf[pl->cur] + pl->fill * 2 : d->pcm;
            aw_synth_frame(&d->syn, &d->frame, pcm);
#else
            mad_synth_frame(&d->synth, &d->frame);
#endif
        }
        t_c = pl_eclock();
        acc_dec += t_b - t_a;
        acc_syn += t_c - t_s;
        if (t_c - t_win > pl_eclock_hz) {       /* once a second: the shares, for Show timings */
            ULONG span = t_c - t_win;
            ps->dec_pct = (UBYTE)((unsigned long long)acc_dec * 100 / span);
            ps->synth_pct = (UBYTE)((unsigned long long)acc_syn * 100 / span);
            /* all of it, to a tenth: the native PowerPC figure on OS4 and MorphOS */
            ps->dec_pm = (UWORD)((unsigned long long)(acc_dec + acc_syn) * 1000 / span);
            acc_dec = acc_syn = 0;
            t_win = t_c;
        }
#ifdef AW_SYNTH060
        if (!df) {
            ULONG n = 32 * MAD_NSBSAMPLES(&d->frame.header), part;
            if (pcm != d->pcm) {
                pl->fill += n;
                if (pl->fill == pl->afr) ahi_send(pl);
            } else for (; n; n -= part, pcm += part * 2) {
                part = pl->afr - pl->fill;
                if (part > n) part = n;
                memcpy(pl->buf[pl->cur] + pl->fill * 2, pcm, part * 4);
                pl->fill += part;
                if (pl->fill == pl->afr) ahi_send(pl);
            }
        }
#else
        if (!df) {
            struct mad_pcm *pcm = &d->synth.pcm;
            const mad_fixed_t *left = pcm->samples[0];
            const mad_fixed_t *right = pcm->channels == 2 ? pcm->samples[1] : pcm->samples[0];
            unsigned int i;
            for (i = 0; i < pcm->length; i++) {
                WORD *o = pl->buf[pl->cur] + pl->fill * 2;
                o[0] = scale(left[i]);
                o[1] = scale(right[i]);
                if (++pl->fill == pl->afr) ahi_send(pl);
            }
        }
#endif
    }

finish:
    if (df && finished) while (dsp_output(pl, 1)) ;
    /* a radio station that just ended (the server let go): connect again,
       as AmiWave would have to anyway, instead of going on to the next */
    if (finished && pl->src.is_net && result == PC_NONE && reconnect_ok(pl, started)) {
        ahi_drain(pl);
        result = PC_PLAY;
        goto done_err;
    }
    if (finished) ahi_drain(pl);
    else ahi_stop(pl);

    ObtainSemaphore(&ps->lock);
    ps->state = PS_STOPPED;
    ps->message[0] = 0;
    ps->finished = finished;
    ReleaseSemaphore(&ps->lock);
    notify(pl);

done_err:
    /* a radio station that broke off while playing (timed out, connection
       lost): connect again, a few times */
    if (result == PC_NONE && pl->src.is_net && ps->state == PS_ERROR && reconnect_ok(pl, started)) {
        ahi_stop(pl);
        result = PC_PLAY;
    }
    if (df) {
        aw_l3_xr_out = NULL;
        ps->dsp_imdct = 0;
        xr_cur = NULL;
        dspmp3_close();
        pl->dsp_direct = FALSE;
        pl->dsp_ahead = 0;
        dspmp3_free(df);
        df = NULL;
        pl->dsp_fails = 0;              /* it was still at it */
    }
    if (mad_used) {
        mad_synth_finish(&d->synth);
        mad_frame_finish(&d->frame);
        mad_stream_finish(&d->stream);
    }
    src_close(&pl->src);
    return result;
}

/* ---- process entry -------------------------------------------------- */

static void player_entry(void)
{
    struct Player *pl;
    struct PlayerShared *ps = g_ps;

    crash_catch(ps);
    pl = AllocVec(sizeof(struct Player), MEMF_ANY | MEMF_CLEAR);
    if (pl) pl->dec = AllocVec(sizeof(struct Decoder), MEMF_ANY | MEMF_CLEAR);

    if (pl && pl->dec) {
        pl->ps = ps;
        /* with an MHI decoder, AHI is only opened if software decoding is needed */
        if (ps->decoder_pref != DEC_MHI) ahi_ensure(pl);

        ps->player_task = FindTask(NULL);
        notify(pl);
        if (!pl->ahi_open && ps->decoder_pref != DEC_MHI)
            set_state(pl, PS_ERROR, "ahi.device not found - please install AHI");

        for (;;) {
            int c = pl->next_cmd;
            pl->next_cmd = PC_NONE;
            if (c == PC_NONE && pl->ahi_open) {
                /* nothing playing: let go of AHI after 3 seconds, so its
                   driver (and its task, z3660ax.audio and the like) stops
                   too. Play opens it again; the wait keeps the next track
                   of a playlist from closing and opening it in between */
                int t;
                for (t = 0; t < 30 && !(SetSignal(0, 0) & CMD_SIGS); t++) Delay(5);
                if (!(SetSignal(0, 0) & CMD_SIGS)) {
                    ahi_stop(pl);
                    ahi_close(pl);
                }
            }
            if (c == PC_NONE) {
                Wait(CMD_SIGS);
                c = take_cmd(pl);
            }
            if (c == PC_QUIT) break;
            if (c == PC_PLAY) pl->next_cmd = play(pl);
            else if (c == PC_STOP) {
                /* another decoder chosen: give mhimdev's DSP back */
                if (ps->decoder_pref != DEC_MHI) mhi_release(pl);
                mhi_reopen(pl);
                set_state(pl, PS_STOPPED, NULL);
            }
        }
        ahi_stop(pl);
        ahi_close(pl);
        if (pl->ppc) ppcdec_close(pl->ppc);
        if (pl->mhi_base) { mhi_release(pl); CloseLibrary(pl->mhi_base); }
        if (ZZ9KBase) { CloseLibrary(ZZ9KBase); ZZ9KBase = NULL; }
#if defined(__mc68000__) && !defined(AW_NO_DSP)
        dspidle_withdraw();
#endif
        src_net_cleanup();
    }
    if (pl) {
        if (pl->dec) FreeVec(pl->dec);
        FreeVec(pl);
    }

    Forbid();                      /* we're gone before the GUI can run */
    ps->player_task = NULL;
    Signal(ps->gui_task, ps->gui_sigmask);
}

/* ---- GUI side -------------------------------------------------------- */

BOOL player_start(struct PlayerShared *ps)
{
    struct Process *proc;
    g_ps = ps;
    ps->player_task = NULL;
    proc = CreateNewProcTags(NP_Entry, AWT player_entry,
#ifdef __MORPHOS__
                             NP_CodeType, CODETYPE_PPC,
#endif
                             NP_Name, AWT "AmiWave Player",
                             NP_StackSize, 65536,
                             NP_Priority, 1,
                             TAG_DONE);
    if (!proc) return FALSE;
    while (!ps->player_task) {
        Wait(ps->gui_sigmask);
        if (ps->player_task) break;
        /* still not there: the process gave up (out of memory) */
        if (!FindTask((STRPTR)"AmiWave Player")) return FALSE;
    }
    return TRUE;
}

void player_command(struct PlayerShared *ps, int cmd, const char *url)
{
    if (!ps->player_task) return;
    ObtainSemaphore(&ps->lock);
    ps->cmd = cmd;
    if (url) aw_strlcpy(ps->cmd_url, url, AW_URL);
    ReleaseSemaphore(&ps->lock);
    Signal(ps->player_task, SIGBREAKF_CTRL_E);
}

void player_quit(struct PlayerShared *ps)
{
    if (!ps->player_task) return;
    player_command(ps, PC_QUIT, NULL);
    Forbid();                      /* it may have gone already */
    if (ps->player_task) Signal(ps->player_task, SIGBREAKF_CTRL_C);
    Permit();
    while (ps->player_task)
        Wait(ps->gui_sigmask);
}
