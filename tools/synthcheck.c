/*
 * The classic build's 68060 synthesis (libmad/synth060.c, synth_a060.S)
 * against libmad's own: every sample must be the same. Runs under vamos (CI).
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "mad.h"
#include "synth060.h"
#ifndef HOST
#include <exec/types.h>
#include "bigstack.h"
#endif

/* as in player.c for the builds without it */
static short scale(mad_fixed_t s)
{
    s += (1L << (MAD_F_FRACBITS - 16));
    if (s >= MAD_F_ONE) s = MAD_F_ONE - 1;
    else if (s < -MAD_F_ONE) s = -MAD_F_ONE;
    return (short)(s >> (MAD_F_FRACBITS + 1 - 16));
}

/* (player.c has these for the program) */
void aw_mad_free(void *p) { free(p); }
void *aw_mad_calloc(size_t a, size_t b) { return calloc(a, b); }
void *aw_mad_malloc(size_t a) { return malloc(a); }

static struct mad_synth ref;
static struct AWSynth syn;
static struct mad_frame fr;
static short out[1152 * 2 + 2];

static int real_main(int argc, char **argv)
{
    int f, i, c, bad = 0, clip = 0, once = 0;
    unsigned long r = 1;
    (void)argc; (void)argv;
    mad_synth_init(&ref);
    aw_synth_init(&syn);
    fr.header.layer = MAD_LAYER_III;
    fr.header.mode = MAD_MODE_STEREO;
    fr.header.samplerate = 44100;
    for (f = 0; f < 60; f++) {
        int loud = f < 15 ? 20 : f < 30 ? 26 : f < 45 ? 28 : 29, ns;
        int alike = f % 10 > 6 || f < 3;        /* the same on both channels, for a while */
        if (f == 50) { fr.header.mode = MAD_MODE_SINGLE_CHANNEL; mad_synth_init(&ref); aw_synth_init(&syn); }
        if (f % 7 == 3) fr.header.flags |= MAD_FLAG_LSF_EXT; else fr.header.flags &= ~MAD_FLAG_LSF_EXT;
        ns = MAD_NSBSAMPLES(&fr.header);
        for (c = 0; c < 2; c++)
            for (i = 0; i < 36 * 32; i++) {
                r = (r * 1103515245UL + 12345UL) & 0xffffffffUL;
                fr.sbsample[c][i / 32][i % 32] = c && alike ? fr.sbsample[0][i / 32][i % 32]
                                               : f == 20 ? 0 : (mad_fixed_t)((long)(int)r >> (31 - loud + (i % 32) / 6));
            }
        mad_synth_frame(&ref, &fr);
        out[ns * 64] = out[ns * 64 + 1] = 0x1234;
        aw_synth_frame(&syn, &fr, out);
        once += syn.twin;
        if (out[ns * 64] != 0x1234 || out[ns * 64 + 1] != 0x1234) bad++;
        for (i = 0; i < ns * 32; i++)
            for (c = 0; c < 2; c++) {
                short w = scale(ref.pcm.samples[ref.pcm.channels == 2 ? c : 0][i]);
                if (w == 32767 || w == -32768) clip++;
                if (out[i * 2 + c] != w && bad++ < 5) printf("frame %d, %d.%d: %d, should be %d\n", f, i, c, out[i * 2 + c], w);
            }
    }
    printf("synthesis: %d wrong; %d clipped, %d frames with one channel worked out\n", bad, clip, once);
    return bad ? 5 : 0;
}

#ifdef HOST
int main(void) { return real_main(0, NULL); }
#else
AW_MAIN(real_main)
#endif
