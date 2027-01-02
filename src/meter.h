/*
 * AmiWave - numbers for the DSPMonitor, ARMMonitor and PPCMonitor tools, published under a
 * public semaphore while AmiWave runs. Readers: Forbid(), FindSemaphore(),
 * read, Permit() - or ObtainSemaphoreShared on it.
 */
#ifndef AW_METER_H
#define AW_METER_H

#include <exec/types.h>
#include <exec/semaphores.h>

#define AW_METER_NAME    "AmiWave meter"
#define AW_METER_VERSION 6

struct AWMeter {
    struct SignalSemaphore sem;     /* ln_Name = AW_METER_NAME */
    ULONG version;
    /* the DSP3210 visualiser */
    ULONG dsp_active;               /* AmiWave has the DSP running         */
    ULONG dsp_frames;               /* frames the DSP has computed (count) */
    ULONG dsp_us_per_frame;         /* measured time the DSP needs for one */
    /* the ZZ9000 ARM renderer */
    ULONG arm_active;
    ULONG arm_frames;
    /* version 2: the 68k + DSP3210 MP3 decoder */
    LONG  dec_pct;                  /* how busy it keeps the DSP, 0..100; -1: not decoding */
    ULONG dec_mode;                 /* AW_DEC_... */
    /* version 3: the PowerPC. Classic: the WarpOS decoder and drawing; OS4
       and MorphOS: AmiWave itself runs on it (its decoding and drawing) */
    LONG  ppc_dec_pm;               /* decoding's share, tenths of %; -1: not decoding there */
    LONG  ppc_draw_pm;              /* drawing's share (and the visualiser's maths); -1: none */
    ULONG ppc_native;               /* 1: AmiWave is a PowerPC program (OS4, MorphOS) */
    /* version 4: the beat, and the DSP lent to DSP Fractal. The guest_ fields
       are the guest's to write (in Forbid()), the rest AmiWave's. */
    ULONG playing;                  /* music is playing now */
    ULONG bass_seq;                 /* bass levels written so far, 25 a second while a guest is there */
    UWORD bass[8];                  /* the last ones: level n is bass[n & 7] */
    ULONG dsp_wanted;               /* AmiWave decodes with the DSP or is about to: let go of it */
    ULONG guest_beat;               /* counts up while the guest runs; 0: none */
    ULONG guest_dsp;                /* the guest has the DSP */
    /* version 5 */
    ULONG listener_beat;            /* as guest_beat, for programs that only want the beat (ARM and 68k Fractal) */
    /* version 6 */
    ULONG mhi_dsp;                  /* playing by an MHI driver that decodes on the DSP (mhimdev) */
};

/* DSP Fractal's own, for DSP Monitor (and PPC Fractal's): under a public semaphore while it runs */
#define FRACTAL_METER_NAME    "AmiWave DSP Fractal"
#define FRACTAL_METER_VERSION 1
#define GALAXY_METER_NAME     "AmiWave DSP Galaxy"      /* DSP Galaxy's */
#define PPCFRACTAL_METER_NAME "AmiWave PPC Fractal"     /* PPC Fractal's, for PPC Monitor */
struct FractalMeter {
    struct SignalSemaphore sem;
    ULONG version;
    LONG  pct;                      /* how busy it keeps the DSP, 0..100; -1: it hasn't got it */
    char  what[40];                 /* the fractal it works out */
};

#define AW_DEC_IMDCT 1              /* the DSP does the IMDCT as well as the synthesis */
#define AW_DEC_HALF  2              /* half quality */

#endif
