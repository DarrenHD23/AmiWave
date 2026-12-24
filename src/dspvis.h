/*
 * AmiWave - spectrum analyser on the AA3000+'s DSP3210
 */
#ifndef AW_DSPVIS_H
#define AW_DSPVIS_H

#include <exec/types.h>

/* Starts the DSP program (PROGDIR:AmiWave.dsp) through dsp3210.device and
   dsp3210.library. FALSE with a reason in err (128 bytes) if there is no
   DSP, no drivers, or the DSP doesn't answer. */
BOOL dspvis_open(char *err);
void dspvis_close(void);
BOOL dspvis_active(void);
/* 1: the DSP is free, 0: something has it open, -1: no DSP driver */
int dsp_probe(void);

/* frames the DSP has finished, and one frame's time in microseconds
   (measured by handing it a frame and watching; call rarely) */
extern ULONG dspvis_done_frames;
ULONG dspvis_measure(const short *samples, const int *edges, int nbands, ULONG (*clock)(void), ULONG clock_hz);

/* Once per visualiser frame. Collects the DSP's answer to the previous
   frame into lg8[] (log2 of band magnitude * 8, same scale as vis.c) and
   hands it the next 256 samples and band table (edges[0..nbands], FFT
   bins). Returns 1 when lg8[] was filled, 0 when the DSP is still busy,
   -1 when the DSP stopped answering (it is then shut down). */
int dspvis_frame(const short *samples, const int *edges, int nbands, long *lg8);

#endif
