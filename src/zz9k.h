/*
 * AmiWave - the ZZ9000's zz9k.library (BlitterStudio firmware 3):
 * MP3, FLAC and Ogg Vorbis decoded on the card, the PCM read back.
 *
 * Types and offsets follow the zz9k SDK (MIT, Dimitris Panokostas /
 * BlitterStudio); only what AmiWave uses is here.
 */
#ifndef AW_ZZ9K_H
#define AW_ZZ9K_H

#include <exec/types.h>
#include <exec/libraries.h>

typedef struct {
    ULONG handle;
    volatile void *data;            /* NULL for card-only buffers */
    ULONG length;
} ZZ9KShared;

typedef struct {
    ULONG codec;                    /* BeginEx only */
    ULONG input_ring_handle, input_ring_capacity;
    ULONG pcm_ring_handle, pcm_ring_capacity;
    ULONG output_hz, output_channels, output_format;
    ULONG low_water_bytes, high_water_bytes;
    ULONG flags;
} ZZ9KStreamBeginEx;

typedef struct {
    ULONG session, src_handle, src_offset, src_length, flags;
} ZZ9KStreamFeed;

typedef struct {
    ULONG session, state, sample_rate, channels, sample_format;
    ULONG mp3_read, pcm_write, pcm_read;
    ULONG frames_decoded, bytes_consumed, bytes_produced, flags;
} ZZ9KStreamResult;

typedef struct {
    ULONG service_id, version, capability_bits, flags;
    ULONG opcode_base, opcode_count, max_inline_payload;
    char name[21];
} ZZ9KServiceInfo;

enum { ZZ9K_OK = 0, ZZ9K_BUSY = 2, ZZ9K_UNSUPPORTED = 3, ZZ9K_NO_MEMORY = 6 };
enum { ZZ9K_CODEC_MP3 = 1, ZZ9K_CODEC_FLAC = 2, ZZ9K_CODEC_VORBIS = 3 };
#define ZZ9K_FMT_S16BE         2
#define ZZ9K_FMT_S32BE         4       /* FLAC deeper than 16 bits, left-aligned */
#define ZZ9K_ALLOC_HOST_WINDOW (1UL << 0)
#define ZZ9K_ALLOC_CARD_ONLY   (1UL << 1)
#define ZZ9K_FEED_EOF          (1UL << 0)
#define ZZ9K_RES_NEED_INPUT    (1UL << 0)
#define ZZ9K_RES_DONE          (1UL << 2)
#define ZZ9K_RES_BACKPRESSURE  (1UL << 3)
#define ZZ9K_SERVICE_AUDIO     0x0500
#define ZZ9K_SVC_FLAC          (1UL << 25)
#define ZZ9K_SVC_VORBIS        (1UL << 26)
#define ZZ9K_REV_STREAM        22      /* MP3 streams */
#define ZZ9K_REV_STREAM_EX     33      /* FLAC / Vorbis streams */

extern struct Library *ZZ9KBase;

/* A stream call that fails clears its result, session included: keep the
   last good one. */
int zz9k_query_service(ULONG id, ZZ9KServiceInfo *info);
int zz9k_alloc_shared(ULONG length, ULONG align, ULONG flags, ZZ9KShared *buf);
int zz9k_free_shared(ULONG handle);
int zz9k_stream_begin(const ZZ9KStreamBeginEx *d, ZZ9KStreamResult *r);      /* MP3: d->codec ignored */
int zz9k_stream_begin_ex(const ZZ9KStreamBeginEx *d, ZZ9KStreamResult *r);
int zz9k_stream_feed(const ZZ9KStreamFeed *d, ZZ9KStreamResult *r);
int zz9k_stream_read(ULONG session, ULONG ack, ULONG flags, ZZ9KStreamResult *r);
int zz9k_stream_close(ULONG session, ULONG flags, ZZ9KStreamResult *r);

#endif
