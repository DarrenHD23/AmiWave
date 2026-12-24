/*
 * AmiWave - MHI (MPEG Hardware Interface) decoders: the MP3 data goes to a
 * driver library in LIBS:MHI/ (mhiz3660.library, mhimas.library for the
 * Prisma, ...), which decodes and plays it on its own hardware.
 */
#ifndef AW_MHI_H
#define AW_MHI_H

#include <exec/types.h>
#include <exec/libraries.h>
#include <exec/tasks.h>

/* from libraries/mhi.h (MHI SDK) */
#define MHIF_PLAYING      0
#define MHIF_STOPPED      1
#define MHIF_OUT_OF_DATA  2
#define MHIF_PAUSED       3
#define MHIQ_DECODER_NAME 1000
#define MHIQ_IS_HARDWARE  1010
#define MHIP_VOLUME       0          /* 0 muted .. 100 0 dB */
#define MHIP_BASS         3          /* 0 max cut .. 50 flat .. 100 max boost */
#define MHIP_MID          4
#define MHIP_TREBLE       5
#define MHIP_PREFACTOR    6
#define MHIP_MIDBASS      7
#define MHIP_MIDHIGH      8
#define MHIP_BAND1        9          /* 10-band: 32 Hz ... 16 kHz, see mhi_eq_band */
#define MHIQ_BASS_CONTROL 30
#define MHIQ_PREFACTOR_CONTROL 33
#define MHIQ_10_BAND_EQ   35
#define MHIQ_VOLUME_CONTROL 40

/* the parameter for band 0..9 of the 10-band equaliser (MHI SDK) */
#define MHI_EQ_BANDS 10
extern const unsigned char mhi_eq_band[MHI_EQ_BANDS];

/* equaliser presets: gains in dB for 32 Hz ... 16 kHz */
enum { EQ_FLAT, EQ_BASS, EQ_TREBLE, EQ_LOUDNESS, EQ_VOCAL, EQ_ROCK, NEQ };
extern const signed char mhi_eq_preset[NEQ][MHI_EQ_BANDS];
extern const char *const mhi_eq_name[NEQ];

#if defined(__mc68000__)
#define AW_HAVE_MHI 1
#endif

APTR  mhi_alloc_decoder(struct Library *b, struct Task *task, ULONG sigmask);
void  mhi_free_decoder(struct Library *b, APTR h);
BOOL  mhi_queue_buffer(struct Library *b, APTR h, APTR buf, ULONG size);
APTR  mhi_get_empty(struct Library *b, APTR h);
ULONG mhi_get_status(struct Library *b, APTR h);
void  mhi_play(struct Library *b, APTR h);
void  mhi_stop(struct Library *b, APTR h);
void  mhi_pause(struct Library *b, APTR h);
ULONG mhi_query(struct Library *b, ULONG q);
void  mhi_set_param(struct Library *b, APTR h, UWORD param, ULONG value);

#endif
