/*
 * DSPTest - tries AmiWave's MP3 work on the DSP3210, outside AmiWave.
 *
 *   DSPTest [P=PASSES n] [FRAMES n] [HALF] [RAM=CARD|BOARD|CHIP]
 *
 * RAM chooses where the DSP's buffers go (its filter history, the frames
 * it reads and the PCM it writes): the CPU card's RAM, the A3000's own
 * 32-bit RAM on the motherboard, or Chip RAM. Default: as AmiWave
 * (ENV:AmiWave/DSPRAM; not set: Chip RAM with DSPCOMPAT, else BOARD).
 *
 * Opens the DSP through dsp3210.library the way AmiWave does (src/dspmp3.c,
 * PROGDIR:AmiWaveMP3.dsp, or AmiWaveMP3h.dsp with HALF), feeds it MP3
 * frames' subband samples (made up, music-like, the same every run) and
 * checks each PCM sample it gives back against libmad's own synthesis on
 * the 68k. Every pass is FRAMES frames (default 100, about 2.6 seconds of
 * music at 44.1 kHz), queued four at a time as AmiWave does.
 *
 * One line a pass:  calculating synth, pass 1 - 0 errors
 * An error is a sample more than 2 off libmad's (the DSP works in floats,
 * libmad in fixed point: 1 off is normal). libmad here is the accurate
 * kind (64-bit sums, as AmiWave's PPC and Vampire builds), not the classic
 * build's quick one, which is itself a few steps off. It also watches the
 * DSP's device request: if anything has written over it (the cause of an
 * "IO after close" alert, 0100000C), it says so. Ctrl-C stops it. Returns 0 when
 * every pass was clean, 10 (ERROR) otherwise, 20 when the DSP couldn't be
 * opened or stopped answering.
 */
#include <exec/types.h>
#include <exec/memory.h>
#include <dos/dos.h>
#include <dos/rdargs.h>
#include <devices/timer.h>
#include <proto/exec.h>
#include <proto/dos.h>
#include <proto/timer.h>
#include <stdio.h>
#include <string.h>
#include "mad.h"
#include "dspmp3.h"

static const char ver[] = "$VER: DSPTest 1.5 (" AW_DATE ")";
/* libnix: a stack of its own this big, whatever the Shell's is */
unsigned long __stack = 65536;

/* what src/dspmp3.c takes from the rest of AmiWave */
volatile const char *aw_player_where;
volatile ULONG aw_player_beat;
void aw_strlcpy(char *dst, const char *src, LONG size)
{
    if (size <= 0) return;
    while (--size > 0 && *src) *dst++ = *src++;
    *dst = 0;
}

#define TOLERANCE 2
#define NSLOTS 36                       /* a layer III frame */
#define NJOB (DSPMP3_QUEUE + 1)

struct Device *TimerBase;
static struct timerequest treq;

static ULONG now_ms(void)
{
    struct timeval tv;
    GetSysTime(&tv);
    return (ULONG)tv.tv_secs * 1000 + tv.tv_micro / 1000;
}

/* the same numbers every run */
static ULONG seed;
static LONG rnd(void)
{
    seed = seed * 1103515245UL + 12345;
    return (LONG)(seed >> 8) & 0xFFFF;
}

/* a frame's subband samples: a few loud low bands, quieter high ones,
   some noise - roughly what music gives the synthesis. Subbands 16-31 stay
   empty with half (the half-rate module uses only 0-15) */
static void make_frame(mad_fixed_t sb[2][36][32], int nbands, ULONG n)
{
    int ch, s, b;
    memset(sb, 0, sizeof(mad_fixed_t) * 2 * 36 * 32);
    for (ch = 0; ch < 2; ch++)
        for (s = 0; s < NSLOTS; s++)
            for (b = 0; b < nbands; b++) {
                LONG amp = (LONG)(MAD_F_ONE / 8) / (b + 1);          /* quieter up the bands, no clipping */
                LONG wave = ((LONG)((n * 36 + s) * (b + 3) + ch * 7) % 64) - 32;  /* a slow saw */
                LONG noise = rnd() - 0x8000;
                sb[ch][s][b] = (mad_fixed_t)(wave * (amp / 32) + noise * (amp >> 18));
            }
}

static WORD to16(mad_fixed_t s)           /* as AmiWave's 68k decoders */
{
    s += (1L << (MAD_F_FRACBITS - 16));
    if (s >= MAD_F_ONE) s = MAD_F_ONE - 1;
    else if (s < -MAD_F_ONE) s = -MAD_F_ONE;
    return (WORD)(s >> (MAD_F_FRACBITS + 1 - 16));
}

int main(void)
{
    static const char tmpl[] = "P=PASSES/K/N,FRAMES/K/N,HALF/S,RAM/K";
    LONG args[4] = { 0, 0, 0, 0 };
    struct RDArgs *ra;
    LONG passes = 10, frames = 100, pass;
    int half, rc = 0, sps, nbands;
    ULONG total_errors = 0;
    char err[128];
    /* 23 KB between them: not on the stack (the Shell's is often 4 KB,
       and running past it writes over whatever lies below) */
    static struct mad_frame frame;
    static struct mad_synth synth;
    mad_fixed_t (*sb)[2][36][32] = NULL;      /* NJOB of them, for the DSP */
    WORD (*ref)[NSLOTS * 32 * 2] = NULL;       /* libmad's answers, per job */

    ra = ReadArgs((STRPTR)tmpl, args, NULL);
    if (!ra) { PrintFault(IoErr(), (STRPTR)"DSPTest"); return 20; }
    if (args[0]) passes = *(LONG *)args[0];
    if (args[1]) frames = *(LONG *)args[1];
    half = args[2] != 0;
    if (args[3]) {
        char c = *(char *)args[3] | 0x20;
        dspmp3_ram = c == 'b' ? 1 : c == 'c' && (((char *)args[3])[1] | 0x20) == 'h' ? 2 : 0;
    }
    FreeArgs(ra);
    if (passes < 1) passes = 1;
    if (frames < 1) frames = 1;

    if (OpenDevice((STRPTR)TIMERNAME, UNIT_MICROHZ, (struct IORequest *)&treq, 0)) {
        printf("DSPTest: no timer.device\n");
        return 20;
    }
    TimerBase = treq.tr_node.io_Device;

    sb = dspmp3_alloc(sizeof(*sb) * NJOB);
    ref = AllocVec(sizeof(*ref) * NJOB, MEMF_ANY | MEMF_CLEAR);
    if (!sb || !ref) {
        printf("DSPTest: out of memory\n");
        rc = 20;
        goto out;
    }
    if (!dspmp3_open(err, half)) {
        printf("DSPTest: %s\n", err);
        rc = 20;
        goto out;
    }
    sps = dspmp3_slot_frames();
    {
        ULONG a = (ULONG)sb;
        printf("The DSP's buffers: at %08lx, %s\n", (unsigned long)a,
               a < 0x00200000UL ? "Chip RAM" : a < 0x08000000UL ? "the A3000's own RAM (motherboard)" : "the CPU card's RAM");
    }
    nbands = half ? 16 : 32;
    printf("DSP3210: %s, %ld frames a pass (%ld.%ld s of music at %s kHz)\n",
           half ? "AmiWaveMP3h.dsp (half quality)" : "AmiWaveMP3.dsp",
           (long)frames, (long)(frames * 1152 / 44100), (long)(frames * 1152 / 4410 % 10),
           half ? "22.05" : "44.1");

    memset(&frame, 0, sizeof(frame));
    frame.header.layer = MAD_LAYER_III;
    frame.header.mode = MAD_MODE_STEREO;
    frame.header.samplerate = 44100;
    frame.options = half ? MAD_OPTION_HALFSAMPLERATE : 0;

    for (pass = 1; pass <= passes && !rc; pass++) {
        ULONG errors = 0, worst = 0, t0 = now_ms(), t;
        LONG sent = 0, got = 0;
        int dead = 0;
        seed = 1;
        dspmp3_reset();                     /* both start from silence */
        mad_synth_init(&synth);
        while (got < frames) {
            /* keep the DSP's queue full, as AmiWave does */
            while (sent < frames && dspmp3_pending() < DSPMP3_QUEUE) {
                int j = (int)(sent % NJOB), ch, i;
                make_frame(frame.sbsample, nbands, (ULONG)sent);
                {   /* a plain copy, as AmiWave's: exec's copies may use MOVE16
                       on a 68060, which the A3000's RAM and Chip RAM can't do */
                    const ULONG *f = (const ULONG *)frame.sbsample;
                    ULONG *t = (ULONG *)sb[j], n = sizeof(sb[j]) / 4;
                    while (n--) *t++ = *f++;
                }
                mad_synth_frame(&synth, &frame);
                for (i = 0; i < (int)synth.pcm.length; i++)
                    for (ch = 0; ch < 2; ch++) ref[j][i * 2 + ch] = to16(synth.pcm.samples[ch][i]);
                if (!dspmp3_submit(sb[j], 2, NSLOTS, NULL, 0, NULL)) { dead = 1; break; }
                sent++;
            }
            if (dead) break;
            {
                int nslots, ndirect, i, j = (int)(got % NJOB);
                const WORD *p = dspmp3_result(1, &nslots, &ndirect);
                if (!p) { dead = 1; break; }
                for (i = 0; i < (nslots - ndirect) * sps * 2; i++) {
                    LONG d = (LONG)p[i] - ref[j][i];
                    if (d < 0) d = -d;
                    if ((ULONG)d > worst) worst = (ULONG)d;
                    if (d > TOLERANCE) {
                        if (errors < 3)
                            printf("  frame %ld, sample %ld (%s): DSP %ld, 68k %ld\n", (long)got, (long)(i / 2),
                                   (i & 1) ? "right" : "left", (long)p[i], (long)ref[j][i]);
                        errors++;
                    }
                }
                dspmp3_release();
                got++;
            }
            if (SetSignal(0, SIGBREAKF_CTRL_C) & SIGBREAKF_CTRL_C) {
                printf("***Break\n");
                rc = 5;
                break;
            }
        }
        if (dead || dspmp3_dead()) {
            printf("calculating synth, pass %ld - the DSP stopped answering after %ld frames\n", (long)pass, (long)got);
            rc = 20;
            break;
        }
        if (rc) break;
        if (dspmp3_req_damage) {
            printf("  the DSP's device request had been written over (%lu times; io_Device %08lx, io_Unit %08lx)\n",
                   (unsigned long)dspmp3_req_damage, (unsigned long)dspmp3_req_bad_dev, (unsigned long)dspmp3_req_bad_unit);
            dspmp3_req_damage = 0;
        }
        t = now_ms() - t0;
        if (!t) t = 1;
        printf("calculating synth, pass %ld - %lu errors (largest difference %lu, %lu.%lux real time)\n",
               (long)pass, (unsigned long)errors, (unsigned long)worst,
               (unsigned long)(frames * 11520UL * 10 / 441 / t / 10), (unsigned long)(frames * 11520UL * 10 / 441 / t % 10));
        total_errors += errors;
    }
    if (!rc) {
        printf("%ld passes, %lu errors: %s\n", (long)passes, (unsigned long)total_errors,
               total_errors ? "the DSP's results are wrong" : "the DSP worked every time");
        if (total_errors) rc = 10;
    }
    dspmp3_close();
out:
    if (sb) dspmp3_free(sb);
    if (ref) FreeVec(ref);
    CloseDevice((struct IORequest *)&treq);
    (void)ver;
    return rc;
}
