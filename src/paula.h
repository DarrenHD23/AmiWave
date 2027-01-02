/* AmiWave's own sound straight to Paula, without AHI (the 68k builds):
   see paula.c. Elsewhere paula_open() just says no. */
#ifndef AW_PAULA_H
#define AW_PAULA_H
#include <exec/types.h>

BOOL  paula_open(char *err, int errlen);
void  paula_close(void);
/* how fast the screen mode lets Paula play (at the start of a track) */
void  paula_look(void);
/* the sample rate is halved: what is above half of it (11 kHz at 44.1)
   can be left out before */
int   paula_halves(ULONG rate);
/* 16-bit stereo frames (at most PAULA_MOST not played yet, all told).
   band: nothing above the halved rate's limit is in it. Returns the number
   for paula_done() */
ULONG paula_send(const WORD *pcm, ULONG frames, ULONG rate, int volume, int band);
BOOL  paula_done(ULONG n);          /* that has been played */
void  paula_flush(void);            /* silence, now: all of it is done */
ULONG paula_rate(void);             /* what Paula plays at (0: nothing yet) */
#define PAULA_MOST 32768
#endif
