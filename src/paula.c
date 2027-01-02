/*
 * AmiWave - sound straight to Paula
 *
 * Without AHI, its mixing and its driver: the four Paula channels (got from
 * audio.device, so nothing else plays on them meanwhile) in pairs, the high
 * byte of each sample on one at volume 64 and the next 6 bits on the other
 * at volume 1: 14-bit stereo. Channels 0 and 3 are left, 1 and 2 right.
 *
 * The sound lies in a ring of blocks in Chip RAM. Paula keeps the address of
 * the next block by itself; the interrupt as it starts one (43 a second at
 * 44.1 kHz) hands it the one after, or silence when there is none. It is
 * channel 3's, whose DMA slot is the last of the four.
 *
 * Paula gets two samples per channel and screen line: 28.8 kHz at most in a
 * 15 kHz screen mode, which is also what the chips run at behind most RTG
 * screens. So the line rate is measured, and where it isn't enough every
 * other sample is played: 22 kHz for 44.1.
 */
#ifndef PAULA_TEST
#include <exec/types.h>
#include <exec/memory.h>
#include <exec/io.h>
#include <exec/devices.h>
#include <exec/interrupts.h>
#include <exec/execbase.h>
#include <devices/timer.h>
#include <proto/exec.h>
#include <proto/dos.h>
#include <proto/timer.h>
#include <string.h>
#include <stdio.h>

#include "platform.h"
#include "paula.h"
#endif

#if defined(PAULA_TEST) || (defined(__mc68000__) && !defined(__AROS__) && !defined(__amigaos4__) && !defined(__MORPHOS__))

#define BLK   1024                  /* frames in a block */
#define NBLK  32                    /* blocks in the ring: PAULA_MOST frames */
#define BLKB  (BLK * 4)             /* its bytes: BLK for each channel */

enum { ALL, ODD_OUT, MEAN };        /* every sample; every other one; the same, smoothed */

/* 16-bit stereo to one block: left high, left low, right high, right low */
static inline __attribute__((always_inline))
const WORD *to_block(ULONG *d, const WORD *s, LONG vol, WORD *prev, const int how)
{
    int i, j;
    LONG pl = prev[0], pr = prev[1];
    for (i = 0; i < BLK / 4; i++, d++) {
        ULONG lh = 0, ll = 0, rh = 0, rl = 0;
        for (j = 0; j < 4; j++) {
            LONG l = s[0], r = s[1];
            if (how == ALL) s += 2;
            else {
                if (how == MEAN) {
                    LONG ol = s[2], or = s[3];
                    l = (pl + 2 * l + ol) >> 2;
                    r = (pr + 2 * r + or) >> 2;
                    pl = ol; pr = or;
                }
                s += 4;
            }
            l = l * vol >> 6;
            r = r * vol >> 6;
            lh = lh << 8 | ((l >> 8) & 0xff);
            ll = ll << 8 | ((l >> 2) & 0x3f);
            rh = rh << 8 | ((r >> 8) & 0xff);
            rl = rl << 8 | ((r >> 2) & 0x3f);
        }
        d[0] = lh;
        d[BLK / 4] = ll;
        d[BLK / 2] = rh;
        d[BLK * 3 / 4] = rl;
    }
    prev[0] = pl; prev[1] = pr;
    return s;
}

static const WORD *fill_block(ULONG *d, const WORD *s, LONG vol, WORD *prev, int how)
{
    if (how == ALL) return to_block(d, s, vol, prev, ALL);
    if (how == ODD_OUT) return to_block(d, s, vol, prev, ODD_OUT);
    return to_block(d, s, vol, prev, MEAN);
}

#ifndef PAULA_TEST

extern struct Device *TimerBase;

/* ---- audio.device, as much as is needed (devices/audio.h) ---- */
struct PIOAudio {
    struct IORequest ioa_Request;
    WORD             ioa_AllocKey;
    UBYTE           *ioa_Data;
    ULONG            ioa_Length;
    UWORD            ioa_Period;
    UWORD            ioa_Volume;
    UWORD            ioa_Cycles;
    struct Message   ioa_WriteMsg;
};

#define REGW(o) (*(volatile UWORD *)(0xdff000UL + (o)))
#define REGL(o) (*(volatile ULONG *)(0xdff000UL + (o)))
#define VHPOSR  0x006
#define INTENAR 0x01c
#define DMACON  0x096
#define INTENA  0x09a
#define INTREQ  0x09c
#define ADKCON  0x09e
#define AUDLC(c)  (0x0a0 + (c) * 16)
#define AUDLEN(c) (0x0a4 + (c) * 16)
#define AUDPER(c) (0x0a6 + (c) * 16)
#define AUDVOL(c) (0x0a8 + (c) * 16)
#define AUDDAT(c) (0x0aa + (c) * 16)
#define AUD3_BIT  10
#define CIAA_PRA  (*(volatile UBYTE *)0xbfe001UL)

static struct {
    ULONG ring;                     /* Chip RAM: NBLK blocks, and one of silence */
    volatile ULONG put;             /* blocks filled so far */
    volatile ULONG taken;           /* ... handed to Paula */
    volatile ULONG done;            /* ... played to their end */
    volatile ULONG ticks;           /* blocks begun, silence too */
    volatile UBYTE playing, armed;  /* this one, and the next: a real one, not silence */
} p;
static struct MsgPort *port;
static struct PIOAudio *io;
static struct Interrupt irq, *old_irq;
static UBYTE *mem;
static BOOL is_open, running, fast;
static UBYTE old_filter;
static UWORD old_ena;
static ULONG clock_hz, out_rate, seen_ticks, seen_t;
static WORD prev[2];
static char said[120];

extern void aw_log_line(const char *what);

static void arm(void)
{
    ULONG a = p.ring + (ULONG)NBLK * BLKB;
    UBYTE real = 0;
    if (p.taken != p.put) {
        a = p.ring + (p.taken % NBLK) * BLKB;
        p.taken++;
        real = 1;
    }
    REGL(AUDLC(0)) = a;
    REGL(AUDLC(3)) = a + BLK;
    REGL(AUDLC(1)) = a + BLK * 2;
    REGL(AUDLC(2)) = a + BLK * 3;
    p.armed = real;
}

/* Paula has just begun the block it was given last */
void aw_paula_isr(void);
void aw_paula_entry(void);
void aw_paula_isr(void)
{
    REGW(INTREQ) = 1 << AUD3_BIT;
    p.ticks++;
    if (p.playing) p.done++;
    p.playing = p.armed;
    arm();
}
/* an interrupt handler may change d0/d1/a0/a1/a5/a6, as may a C function but for the last two */
__asm__(
    "   .text\n"
    "   .even\n"
    "   .globl _aw_paula_entry\n"
    "_aw_paula_entry:\n"
    "   jsr _aw_paula_isr\n"
    "   rts\n");

static ULONG eclock(void)
{
    struct EClockVal ev;
    if (!TimerBase) return 0;
    ReadEClock(&ev);
    return ev.ev_lo;
}

static void stop(void)
{
    int c;
    Disable();
    REGW(DMACON) = 0x000f;
    REGW(INTENA) = 1 << AUD3_BIT;
    REGW(INTREQ) = 0x0780;
    for (c = 0; c < 4; c++) REGW(AUDVOL(c)) = 0;
    p.taken = p.done = p.put;
    p.playing = p.armed = 0;
    Enable();
    if (running) Delay(1);          /* the channels notice at their next sample or two */
    running = FALSE;
}

static void start(ULONG rate)
{
    UWORD per = (UWORD)((clock_hz + rate / 2) / rate);
    int c;
    Disable();
    REGW(ADKCON) = 0x00ff;          /* no channel modulates another */
    REGW(INTREQ) = 0x0780;
    for (c = 0; c < 4; c++) {
        REGW(AUDLEN(c)) = BLK / 2;
        REGW(AUDPER(c)) = per;
        REGW(AUDVOL(c)) = c == 0 || c == 1 ? 64 : 1;
    }
    arm();
    REGW(INTENA) = 0x8000 | 1 << AUD3_BIT;
    REGW(DMACON) = 0x820f;          /* all four at once: they stay in step */
    Enable();
    seen_ticks = p.ticks;
    seen_t = eclock();
    out_rate = rate;
    running = TRUE;
}

/* the chips' screen lines per second. Being interrupted only makes it look
   slower, so the best of a few short looks */
static ULONG line_rate(void)
{
    struct EClockVal ev;
    ULONG hz, best = 0;
    int k;
    if (!TimerBase) return 15625;
    hz = ReadEClock(&ev);
    for (k = 0; k < 4; k++) {
        ULONG t0, t, n = 0;
        UBYTE last, v;
        Forbid();
        last = REGW(VHPOSR) >> 8;
        t0 = eclock();
        do {
            int i;
            for (i = 0; i < 8; i++) {
                v = REGW(VHPOSR) >> 8;
                if ((UBYTE)(v - last) < 32) n += (UBYTE)(v - last);     /* (not the jump back to the top) */
                last = v;
            }
            t = eclock() - t0;
        } while (t < hz / 1000);
        Permit();
        n = n * hz / t;
        if (n > best) best = n;
    }
    return best;
}

void paula_look(void)
{
    if (is_open) fast = line_rate() > 22500;        /* 45 kHz and more; the modes are about 15, 23, 27-31 kHz */
}

static int halvings(ULONG rate)
{
    ULONG most = fast ? 48000 : clock_hz / 123;
    int n = 0;
    while (rate > most) { rate >>= 1; n++; }
    return n;
}

int paula_halves(ULONG rate) { return is_open && halvings(rate) > 0; }

BOOL paula_open(char *err, int errlen)
{
    static UBYTE all[1] = { 15 };
    const char *why = NULL;
    if (is_open) return TRUE;
    memset(&p, 0, sizeof(p));
    clock_hz = SysBase->ex_EClockFrequency * 5;
    if (clock_hz < 3000000 || clock_hz > 4000000) clock_hz = 3546895;
    port = CreateMsgPort();
    if (port) io = (struct PIOAudio *)CreateIORequest(port, sizeof(struct PIOAudio));
    mem = AllocMem((ULONG)(NBLK + 1) * BLKB, MEMF_CHIP | MEMF_CLEAR);
    if (!io) why = "out of memory";
    else if (!mem) why = "132 KB of Chip RAM needed";
    else {
        io->ioa_Request.io_Message.mn_Node.ln_Pri = 127;        /* nobody takes them away */
        io->ioa_Data = all;
        io->ioa_Length = 1;
        if (OpenDevice((STRPTR)"audio.device", 0, (struct IORequest *)io, 0)) why = "another program is using it";
    }
    if (why) {
        if (mem) FreeMem(mem, (ULONG)(NBLK + 1) * BLKB);
        if (io) DeleteIORequest((struct IORequest *)io);
        if (port) DeleteMsgPort(port);
        mem = NULL; io = NULL; port = NULL;
        if (err && errlen > 0) { strncpy(err, why, errlen - 1); err[errlen - 1] = 0; }
        return FALSE;
    }
    p.ring = (ULONG)mem;
    irq.is_Node.ln_Type = NT_INTERRUPT;
    irq.is_Node.ln_Pri = 0;
    irq.is_Node.ln_Name = (char *)"AmiWave Paula";
    irq.is_Data = NULL;
    irq.is_Code = (void (*)())aw_paula_entry;
    Disable();
    old_ena = REGW(INTENAR) & 0x0780;
    REGW(DMACON) = 0x000f;
    REGW(INTENA) = 0x0780;
    REGW(INTREQ) = 0x0780;
    old_irq = SetIntVector(AUD3_BIT, &irq);
    old_filter = CIAA_PRA & 2;
    CIAA_PRA |= 2;                  /* the power light's filter off: it takes away the treble */
    Enable();
    running = FALSE;
    out_rate = 0;
    prev[0] = prev[1] = 0;
    said[0] = 0;
    is_open = TRUE;
    paula_look();
    return TRUE;
}

void paula_close(void)
{
    if (!is_open) return;
    stop();
    is_open = FALSE;
    Disable();
    SetIntVector(AUD3_BIT, old_irq);
    REGW(INTREQ) = 0x0780;
    if (old_ena) REGW(INTENA) = 0x8000 | old_ena;       /* as audio.device had them */
    if (!old_filter) CIAA_PRA &= ~2;
    Enable();
    CloseDevice((struct IORequest *)io);        /* (the channels are free again) */
    DeleteIORequest((struct IORequest *)io);
    DeleteMsgPort(port);
    FreeMem(mem, (ULONG)(NBLK + 1) * BLKB);
    mem = NULL; io = NULL; port = NULL;
    out_rate = 0;
}

BOOL paula_done(ULONG n) { return !is_open || (LONG)(p.done - n) >= 0; }
void paula_flush(void) { if (is_open) { stop(); prev[0] = prev[1] = 0; } }
ULONG paula_rate(void) { return is_open ? out_rate : 0; }

/* the screen mode changed while playing, and Paula no longer keeps up? */
static void keeps_up(void)
{
    struct EClockVal ev;
    ULONG hz, t, n;
    if (!TimerBase || !running) return;
    hz = ReadEClock(&ev);
    t = ev.ev_lo - seen_t;
    n = p.ticks - seen_ticks;
    if (t < hz) return;
    if (t < hz * 8 && fast && out_rate > 28000 &&
        (unsigned long long)n * BLK * 10 * hz < (unsigned long long)t * out_rate * 8) {
        fast = FALSE;
        aw_log_line("Paula can't keep up in this screen mode: half the sample rate");
    }
    seen_t = ev.ev_lo;
    seen_ticks += n;
}

ULONG paula_send(const WORD *pcm, ULONG frames, ULONG rate, int volume, int band)
{
    static WORD part[BLK * 2 * 2];      /* twice a block's frames, stereo */
    int h, how, k;
    ULONG want, per_block;
    if (!is_open || !rate) return p.put;
    keeps_up();
    h = halvings(rate);
    if (h > 1) h = 1;               /* (no MP3 needs more) */
    want = rate >> h;
    how = !h ? ALL : band ? ODD_OUT : MEAN;
    per_block = (ULONG)BLK << h;
    if (running && want != out_rate) {
        /* what is queued plays out first */
        for (k = 0; k < 150 && p.done != p.put; k++) Delay(1);
        stop();
    }
    while (frames) {
        const WORD *s = pcm;
        ULONG n = frames;
        if (n >= per_block) n = per_block;
        else {                      /* the last bit: silence after it */
            memset(part, 0, sizeof(part));
            CopyMem((APTR)pcm, part, n * 4);
            s = part;
        }
        for (k = 0; k < 150 && p.put - p.done >= NBLK; k++) Delay(1);
        fill_block((ULONG *)(p.ring + (p.put % NBLK) * BLKB), s, volume, prev, how);
        p.put++;
        pcm += n * 2;
        frames -= n;
    }
    if (!running) {
        char l[120];
        start(want);
        sprintf(l, "sound straight to Paula: 14-bit stereo at %lu Hz%s", (unsigned long)want,
                h ? " (this screen mode is too slow for more)" : "");
        if (strcmp(l, said)) { strcpy(said, l); aw_log_line(l); }
    }
    return p.put;
}
#endif /* !PAULA_TEST */

#else

BOOL  paula_open(char *err, int errlen) { if (err && errlen > 0) { strncpy(err, "not on this machine", errlen - 1); err[errlen - 1] = 0; } return FALSE; }
void  paula_close(void) { }
void  paula_look(void) { }
int   paula_halves(ULONG rate) { (void)rate; return 0; }
ULONG paula_send(const WORD *pcm, ULONG frames, ULONG rate, int volume, int band)
{ (void)pcm; (void)frames; (void)rate; (void)volume; (void)band; return 0; }
BOOL  paula_done(ULONG n) { (void)n; return TRUE; }
void  paula_flush(void) { }
ULONG paula_rate(void) { return 0; }
#endif
