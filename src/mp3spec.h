/*
 * AmiWave - the spectrum of an MP3 straight from its bitstream.
 *
 * Layer III stores the music as frequency lines (MDCT coefficients). Reading
 * them takes only the Huffman decoding and requantisation - no inverse
 * transform, no synthesis - so this is cheap. Used for the visualiser while
 * an MHI card decodes the audio (which then never reaches AmiWave).
 */
#ifndef AW_MP3SPEC_H
#define AW_MP3SPEC_H

#define MSPEC_BINS  128           /* like the bins of a 256-point FFT  */
#define MSPEC_RING  512           /* frames remembered (~13 s at 44.1 kHz) */

struct Mp3Spec;

struct Mp3Spec *mp3spec_new(void);
void mp3spec_free(struct Mp3Spec *ms);
/* forget everything (new track, seek); pos is the stream position that follows */
void mp3spec_reset(struct Mp3Spec *ms, unsigned long pos);
/* the next bytes of the stream, as they go to the decoder */
void mp3spec_feed(struct Mp3Spec *ms, const unsigned char *data, long len);
/* the spectrum of the frame playing at stream position pos: per bin,
   ilog2(magnitude) * 8 in the visualiser's FFT scale. 0 if none yet. */
int mp3spec_get(struct Mp3Spec *ms, unsigned long pos, unsigned char *lg);

#endif
