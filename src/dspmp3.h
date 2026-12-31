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
#define DSPMP3_XRBUFS (DSPMP3_QUEUE + 1)   /* one per frame in flight */

/* opens the DSP (exclusively) and loads the module; err gets the reason */
/* half: AmiWaveMP3h.dsp, half the sample rate (16 pcm frames a slot, from
   subbands 0-15; the IMDCT on the DSP too unless ENV:AmiWave/DSPIMDCT = off) */
BOOL dspmp3_open(char *err, int half);
int  dspmp3_slot_frames(void);      /* 32, or 16 at half the rate */
void dspmp3_close(void);
void dspmp3_describe(char *out, int n);

/* where dspmp3_alloc() puts things: -1 as ENV:AmiWave/DSPRAM says (chip,
   board or card; not set: Chip RAM with DSPCOMPAT, else board), 0 the CPU
   card's RAM, 1 the A3000's own 32-bit RAM, 2 Chip RAM (DSPTest). dspmp3_reachable() follows it too: the DSP
   writes PCM straight into AHI's buffers only where it may */
extern int dspmp3_ram;

/* memory the DSP can read and write (Chip RAM, the A3000's own RAM or the
   CPU card's, see dspmp3_ram); cleared. Never copied with
   CopyMemQuick (MOVE16 on a 68060, which these RAMs can't do) */
APTR dspmp3_alloc(ULONG size);
void dspmp3_free(APTR mem);
BOOL dspmp3_reachable(const void *p, ULONG size);

/* jobs queued and not yet collected */
int  dspmp3_pending(void);

/* queues the synthesis of sbsample[2][36][32] (DSP-reachable; flushed from
   the caches here); FALSE if the queue is full. The DSP writes interleaved
   stereo shorts (mono is doubled): the first ndirect slots (32 frames each)
   straight to direct, which must be DSP-reachable, out of the 68k's caches
   and left alone until the result is collected; the rest (all of it when
   direct is NULL) to a buffer of its own */
BOOL dspmp3_submit(const void *sbsample, int nch, int nslots, WORD *direct, int ndirect,
                   const void *xr);

/* the alias reduction and IMDCT on the DSP too: xr block i (0 ..
   DSPMP3_XRBUFS - 1), NULL when that is off (unless ENV:AmiWave/DSPIMDCT = on).
   The block is { 4 x { block type of subbands 0-1, of 2-31, alias,
   sblimit } }, then xr[2 granules][2 channels][576]; given to submit,
   the DSP makes sbsample from it (as floats) first */
ULONG *dspmp3_xr(int i);

/* the DSP can't keep up with the IMDCT as well (gaps in the sound): no
   more xr blocks from now on (until AmiWave is restarted), the DSP's
   overlap handed over to libmad's (*overlap)[2][32][18]. The queue must be
   empty */
void dspmp3_xr_stop(LONG *overlap);

/* the DSP has stalled: the overlap it kept (IMDCT on the DSP) handed to
   libmad's, and dspmp3_close() halting it without waiting for its jobs */
void dspmp3_overlap_out(LONG *overlap);
void dspmp3_abandon(void);

/* the oldest job, once the DSP has finished it, else NULL; with wait, waits
   for it (NULL only if the DSP died). Returns the frames that did not go to
   direct ((nslots - ndirect) * 32 of them, interleaved) */
const WORD *dspmp3_result(int wait, int *nslots, int *ndirect);
void dspmp3_release(void);          /* done with that result */

/* drops queued work and clears the filter history (new stream, seek) */
void dspmp3_reset(void);

/* the DSP's busy meter: call 25 times a second;
   returns the share of the last 2 seconds the DSP was working, 0..100,
   or -1 when it isn't decoding */
int dspmp3_busy(void);

/* times the device request had been changed (io_Device / io_Unit not as
   OpenDevice left them) when a command was about to go: put back each time;
   the first wrong values kept */
extern ULONG dspmp3_req_damage, dspmp3_req_bad_dev, dspmp3_req_bad_unit;

/* the DSP crashed (ST_DEAD) */
BOOL dspmp3_dead(void);

#endif
