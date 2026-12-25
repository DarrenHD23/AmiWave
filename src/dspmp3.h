/*
 * AmiWave - MP3 synthesis on the AA3000+'s DSP3210 (AmiWaveMP3.dsp)
 *
 * The 68k decodes each frame with libmad up to the subband samples; the
 * DSP turns them into 16-bit PCM. Frames go to the DSP through a queue of
 * DSPMP3_QUEUE jobs, so the 68k never waits for it while there is room.
 */
#ifndef AW_DSPMP3_H
#define AW_DSPMP3_H

#include <exec/types.h>

#define DSPMP3_QUEUE 4

/* opens the DSP (exclusively) and loads the module; err gets the reason */
BOOL dspmp3_open(char *err);
void dspmp3_close(void);

/* memory the DSP can read and write (Chip RAM, or the A3000's and the
   CPU card's 32-bit RAM below 0x10000000); AllocVec'd, cleared */
APTR dspmp3_alloc(ULONG size);
void dspmp3_free(APTR mem);
BOOL dspmp3_reachable(const void *p, ULONG size);

/* jobs queued and not yet collected */
int  dspmp3_pending(void);

/* queues the synthesis of sbsample[2][36][32] (DSP-reachable; flushed from
   the caches here); FALSE if the queue is full */
BOOL dspmp3_submit(const void *sbsample, int nch, int nslots);

/* the oldest job's pcm (short [2][36 * 32]) once the DSP has finished it,
   else NULL; with wait, waits for it (NULL only if the DSP died) */
const WORD *dspmp3_result(int wait, int *nch, int *nslots);
void dspmp3_release(void);          /* done with that result */

/* drops queued work and clears the filter history (new stream, seek) */
void dspmp3_reset(void);

/* the DSP's busy meter: call 10 times a second;
   returns the share of the last second the DSP was working, 0..100,
   or -1 when it isn't decoding */
int dspmp3_busy(void);

/* the DSP crashed (ST_DEAD) */
BOOL dspmp3_dead(void);

#endif
