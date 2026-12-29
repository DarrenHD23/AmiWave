/* Paula to AHI: the sound dsp3210mpeg.device plays through audio.device
   (Paula, 14-bit) is caught and played through AHI instead. */
#ifndef AW_PAULA2AHI_H
#define AW_PAULA2AHI_H

/* turns the redirect on or off; returns 0 (and fills err) if it couldn't */
int  p2a_enable(int on, char *err, int errlen);
int  p2a_active(void);
/* requests it has played since it was turned on (for Show timings) */
unsigned long p2a_count(void);
/* a short line of counts (at least 48 bytes) */
void p2a_stats(char *s);

/* watching only: counts the sound dsp3210mpeg's play task writes to
   audio.device (redirected or not), so a stop shows even while its MHI
   side still takes buffers. On while dsp3210mpeg plays for AmiWave */
void p2a_watch(int on);
unsigned long p2a_dsp_writes(void);

#endif
