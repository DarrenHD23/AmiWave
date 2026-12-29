/*
 * AmiWave - the spectrum of an MP3 straight from its bitstream (see mp3spec.h)
 */
#define HAVE_CONFIG_H 1
#if !defined(FPM_DEFAULT) && !defined(FPM_64BIT) && !defined(FPM_INTEL) && !defined(FPM_PPC)
#  if defined(__mc68000__)
#    define FPM_DEFAULT
#  else
#    define FPM_64BIT
#  endif
#endif
#include <stdlib.h>
#include <string.h>
#include "mad.h"
#include "mp3spec.h"

/* libmad's own Layer III decoder, told to stop at the spectrum */
int mad_layer_III(struct mad_stream *stream, struct mad_frame *frame);
extern void (*volatile aw_l3_spec_only)(mad_fixed_t (*xr)[576], unsigned int nch, unsigned int samplerate);
extern volatile int aw_l3_md_only;

#define INSZ 16384

struct Entry {
    unsigned long pos;
    unsigned char lg[MSPEC_BINS];
};

struct Mp3Spec {
    struct mad_stream stream;
    struct mad_frame frame;
    unsigned char in[INSZ + MAD_BUFFER_GUARD];
    long inlen;
    unsigned long in_pos;          /* stream position of in[0] */
    struct Entry ring[MSPEC_RING];
    int head, count;
    unsigned int nframe;           /* Layer III frames seen (every other one is skipped) */
};

/* the hook fills these for the frame being decoded */
static unsigned char cur_lg[MSPEC_BINS];
static int cur_ok;

static int ilog2_8(unsigned long x)      /* the same as vis.c's */
{
    int p = 0;
    unsigned long t = x;
    if (x < 1) return 0;
    while (t > 1) { t >>= 1; p++; }
    if (p >= 3) return p * 8 + (int)((x >> (p - 3)) & 7);
    return p * 8 + (int)((x << (3 - p)) & 7);
}

/* calibration: the visualiser's FFT of 16-bit samples against the MDCT lines
   of the same audio (measured with test files, see ppc/test/specref.c) */
#define LG_OFFSET  0

void aw_l3_spectrum_hook(mad_fixed_t (*xr)[576], unsigned int nch, unsigned int samplerate)
{
    unsigned long best[MSPEC_BINS];
    int i, b;
    (void)samplerate;
    memset(best, 0, sizeof(best));
    for (i = 0; i < 576; i++) {
        /* line i is at (i + 0.5) / 1152 of the sample rate; an FFT bin of
           256 points at 1/256: bin = i * 2 / 9 */
        unsigned long m;
        long a = xr[0][i] < 0 ? -xr[0][i] : xr[0][i];
        long c = (nch > 1) ? (xr[1][i] < 0 ? -xr[1][i] : xr[1][i]) : 0;
        /* both channels: the larger plus half the smaller, as the FFT does */
        m = (a > c) ? (unsigned long)(a + (c >> 1)) : (unsigned long)(c + (a >> 1));
        b = i * 2 / 9;
        if (b < MSPEC_BINS && m > best[b]) best[b] = m;
    }
    for (b = 0; b < MSPEC_BINS; b++) {
        int lg = best[b] >> 16 ? ilog2_8(best[b] >> 16) + LG_OFFSET : 0;
        cur_lg[b] = (unsigned char)(lg < 0 ? 0 : lg > 255 ? 255 : lg);
    }
    cur_ok = 1;
}

struct Mp3Spec *mp3spec_new(void)
{
    struct Mp3Spec *ms = calloc(1, sizeof(*ms));
    if (!ms) return NULL;
    mad_stream_init(&ms->stream);
    mad_frame_init(&ms->frame);
    return ms;
}

void mp3spec_free(struct Mp3Spec *ms)
{
    if (!ms) return;
    mad_frame_finish(&ms->frame);
    mad_stream_finish(&ms->stream);
    free(ms);
}

void mp3spec_reset(struct Mp3Spec *ms, unsigned long pos)
{
    mad_frame_finish(&ms->frame);
    mad_stream_finish(&ms->stream);
    mad_stream_init(&ms->stream);
    mad_frame_init(&ms->frame);
    ms->inlen = 0;
    ms->in_pos = pos;
    ms->head = ms->count = 0;
}

void mp3spec_feed(struct Mp3Spec *ms, const unsigned char *data, long len)
{
    int r;
    while (len > 0) {
        long take = INSZ - ms->inlen;
        if (take > len) take = len;
        memcpy(ms->in + ms->inlen, data, take);
        ms->inlen += take;
        data += take;
        len -= take;

        mad_stream_buffer(&ms->stream, ms->in, ms->inlen);
        for (;;) {
            unsigned long fpos;
            if (mad_header_decode(&ms->frame.header, &ms->stream)) {
                if (ms->stream.error == MAD_ERROR_BUFLEN) break;
                if (MAD_RECOVERABLE(ms->stream.error)) continue;
                break;
            }
            fpos = ms->in_pos + (unsigned long)(ms->stream.this_frame - ms->in);
            if (ms->frame.header.layer != MAD_LAYER_III) continue;
            cur_ok = 0;
            /* the spectrum of every other frame (about 19 a second, against
               the visualiser's 25 pictures): the ones between only keep the
               bit reservoir going */
            aw_l3_md_only = ms->nframe++ & 1;
            aw_l3_spec_only = aw_l3_spectrum_hook;
            r = mad_layer_III(&ms->stream, &ms->frame);
            aw_l3_spec_only = NULL;
            if (aw_l3_md_only) {
                aw_l3_md_only = 0;
                if (r == -1 && ms->stream.error == MAD_ERROR_BUFLEN) break;
                continue;
            }
            if (r == -1 && !cur_ok) {
                if (ms->stream.error == MAD_ERROR_BUFLEN) break;
                continue;                 /* e.g. the bit reservoir isn't there yet */
            }
            if (cur_ok) {
                struct Entry *e = &ms->ring[ms->head];
                e->pos = fpos;
                memcpy(e->lg, cur_lg, MSPEC_BINS);
                ms->head = (ms->head + 1) % MSPEC_RING;
                if (ms->count < MSPEC_RING) ms->count++;
            }
        }
        /* keep what's not decoded yet */
        {
            const unsigned char *next = ms->stream.next_frame ? ms->stream.next_frame : ms->in;
            long keep = ms->in + ms->inlen - next;
            if (keep < 0) keep = 0;
            if (keep >= INSZ) keep = 0;               /* garbage: start over */
            memmove(ms->in, ms->in + ms->inlen - keep, keep);
            ms->in_pos += ms->inlen - keep;
            ms->inlen = keep;
        }
    }
}

int mp3spec_get(struct Mp3Spec *ms, unsigned long pos, unsigned char *lg)
{
    int i, best = -1;
    unsigned long bp = 0;
    for (i = 0; i < ms->count; i++) {
        int k = (ms->head - 1 - i + MSPEC_RING) % MSPEC_RING;
        struct Entry *e = &ms->ring[k];
        if (e->pos <= pos && (best < 0 || e->pos > bp)) { best = k; bp = e->pos; }
        if (best >= 0 && e->pos < bp) break;
    }
    if (best < 0) return 0;
    memcpy(lg, ms->ring[best].lg, MSPEC_BINS);
    return 1;
}
