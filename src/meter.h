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
#define AW_METER_VERSION 3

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
};
#define AW_DEC_IMDCT 1              /* the DSP does the IMDCT as well as the synthesis */
#define AW_DEC_HALF  2              /* half quality */

#endif
