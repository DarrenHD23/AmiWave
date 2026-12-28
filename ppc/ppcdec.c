/*
 * AmiWave PowerPC decoder module (WarpOS)
 *
 * libmad compiled for PowerPC, driven by the 68k player through RunPPC.
 * Each call takes a chunk of MP3 data and fills a 16-bit stereo buffer;
 * the decoder state stays in the heap the 68k side gave us, so a call
 * can stop when the output is full and carry on next time.
 *
 * No C library and no OS calls: just memory in, memory out.
 */
#include <stddef.h>
#include "mad.h"
#include "awppc.h"
#include "awversion.h"

__attribute__((used)) static const char version[] = AW_VERSTAG("AmiWave.ppc");

#define HIDDEN __attribute__((visibility("hidden")))

#define PS_MAGIC   0x50535431UL        /* 'PST1' */
#define INBUF      32768
#define CARRY_MAX  1152
#define ARENA      (24 * 1024)
#define NBLK       8

struct Blk {
    unsigned char *p;
    unsigned long size;
    int used;
};

struct PState {
    unsigned long magic;
    struct mad_stream stream;
    struct mad_frame frame;
    struct mad_synth synth;
    int mad_ready;
    unsigned long inlen;
    int guard_added;
    unsigned long rate, bitrate, channels;
    unsigned long carry_pos, carry_len, carry_rate;
    short carry[CARRY_MAX * 2];
    struct Blk blk[NBLK];
    int nblk;
    unsigned long arena_used;
    unsigned char arena[ARENA];
    unsigned char inbuf[INBUF + MAD_BUFFER_GUARD];
};

static struct PState *st;

void *memcpy(void *, const void *, size_t);
void *memmove(void *, const void *, size_t);
void *memset(void *, int, size_t);

/* ---- libmad's allocations, served from the arena ---------------------- */

HIDDEN void *aw_mad_malloc(size_t n)
{
    int i;
    n = (n + 7) & ~7UL;
    for (i = 0; i < st->nblk; i++)
        if (!st->blk[i].used && st->blk[i].size >= n) {
            st->blk[i].used = 1;
            return st->blk[i].p;
        }
    if (st->nblk >= NBLK || st->arena_used + n > ARENA) return 0;
    st->blk[st->nblk].p = st->arena + st->arena_used;
    st->blk[st->nblk].size = n;
    st->blk[st->nblk].used = 1;
    st->arena_used += n;
    return st->blk[st->nblk++].p;
}

HIDDEN void *aw_mad_calloc(size_t n, size_t s)
{
    void *p = aw_mad_malloc(n * s);
    if (p) memset(p, 0, n * s);
    return p;
}

HIDDEN void aw_mad_free(void *p)
{
    int i;
    for (i = 0; i < st->nblk; i++)
        if (st->blk[i].p == p) st->blk[i].used = 0;
}

/* ---- helpers ----------------------------------------------------------- */

static inline short scale(mad_fixed_t s)
{
    s += (1L << (MAD_F_FRACBITS - 16));
    if (s >= MAD_F_ONE) s = MAD_F_ONE - 1;
    else if (s < -MAD_F_ONE) s = -MAD_F_ONE;
    return (short)(s >> (MAD_F_FRACBITS + 1 - 16));
}

static void mad_start(void)
{
    mad_stream_init(&st->stream);
    mad_frame_init(&st->frame);
    mad_synth_init(&st->synth);
    st->mad_ready = 1;
    st->inlen = 0;
    st->guard_added = 0;
    st->rate = st->bitrate = st->channels = 0;
    st->carry_pos = st->carry_len = 0;
}

static void mad_stop(void)
{
    if (!st->mad_ready) return;
    mad_synth_finish(&st->synth);
    mad_frame_finish(&st->frame);
    mad_stream_finish(&st->stream);
    st->mad_ready = 0;
}

/* The PPC's data cache and memory the 68k shares: on cards where the two
   don't watch each other's caches (PCI cards like the Sonnet, with
   SonnetAmiga's powerpc.library) a stale line here would give the 68k old
   sound (static) or the PPC old input. So every shared block is written
   out and dropped from the cache: what the 68k wrote before reading it,
   and what the PPC wrote before going back */
HIDDEN void aw_dc_flush(const void *p, unsigned long len)
{
    unsigned long a = (unsigned long)p & ~31UL, e = (unsigned long)p + len;
    if (!p || !len) return;
    for (; a < e; a += 32) __asm__ volatile("dcbf 0,%0" : : "r"(a) : "memory");
    __asm__ volatile("sync" : : : "memory");
}

static unsigned long remaining(void)
{
    if (!st->stream.buffer || !st->stream.next_frame) return 0;
    return st->stream.bufend - st->stream.next_frame;
}

/* move the undecoded rest to the front and append new bytes */
static unsigned long feed(const unsigned char *in, unsigned long len)
{
    unsigned long remain = remaining(), take;
    if (remain && st->stream.next_frame != st->inbuf)
        memmove(st->inbuf, st->stream.next_frame, remain);
    take = INBUF - remain;
    if (take > len) take = len;
    if (take) memcpy(st->inbuf + remain, in, take);
    st->inlen = remain + take;
    mad_stream_buffer(&st->stream, st->inbuf, st->inlen);
    st->stream.error = MAD_ERROR_NONE;
    return take;
}

static void add_guard(void)
{
    unsigned long remain = remaining();
    if (remain && st->stream.next_frame != st->inbuf)
        memmove(st->inbuf, st->stream.next_frame, remain);
    memset(st->inbuf + remain, 0, MAD_BUFFER_GUARD);
    st->inlen = remain + MAD_BUFFER_GUARD;
    mad_stream_buffer(&st->stream, st->inbuf, st->inlen);
    st->stream.error = MAD_ERROR_NONE;
    st->guard_added = 1;
}

/* ---- decoding ----------------------------------------------------------- */

static long decode(struct AWPPCJob *j)
{
    short *out = (short *)j->out;
    unsigned long max = j->out_max, n = 0;
    unsigned long out_rate = 0;
    long status = AWPPC_OK;

    /* 1. what was left over from the last frame */
    if (st->carry_pos < st->carry_len) {
        out_rate = st->carry_rate;
        while (n < max && st->carry_pos < st->carry_len) {
            out[n * 2] = st->carry[st->carry_pos * 2];
            out[n * 2 + 1] = st->carry[st->carry_pos * 2 + 1];
            n++;
            st->carry_pos++;
        }
    }

    /* 2. new input */
    j->in_taken = 0;
    if (j->in_len) {
        aw_dc_flush((const void *)j->in, j->in_len);     /* what the 68k just put there */
        j->in_taken = feed((const unsigned char *)j->in, j->in_len);
    }
    else if (j->eof && !st->guard_added)
        add_guard();

    /* 3. frames */
    while (n < max) {
        struct mad_pcm *pcm;
        unsigned int i;

        if (!st->stream.buffer) { status = AWPPC_NEED_INPUT; break; }
        if (mad_frame_decode(&st->frame, &st->stream)) {
            if (st->stream.error == MAD_ERROR_BUFLEN) {
                status = st->guard_added ? AWPPC_DONE : AWPPC_NEED_INPUT;
                break;
            }
            if (MAD_RECOVERABLE(st->stream.error)) continue;
            status = AWPPC_ERR_DECODE;
            break;
        }
        st->rate = st->frame.header.samplerate;
        st->bitrate = st->frame.header.bitrate;
        st->channels = MAD_NCHANNELS(&st->frame.header);

        mad_synth_frame(&st->synth, &st->frame);
        pcm = &st->synth.pcm;

        /* a new sample rate starts a new buffer on the 68k side */
        if (out_rate && pcm->samplerate != out_rate && n > 0) {
            for (i = 0; i < pcm->length && i < CARRY_MAX; i++) {
                st->carry[i * 2] = scale(pcm->samples[0][i]);
                st->carry[i * 2 + 1] = scale(pcm->samples[pcm->channels == 2 ? 1 : 0][i]);
            }
            st->carry_pos = 0;
            st->carry_len = i;
            st->carry_rate = pcm->samplerate;
            status = AWPPC_OK;
            break;
        }
        out_rate = pcm->samplerate;

        {
            const mad_fixed_t *l = pcm->samples[0];
            const mad_fixed_t *r = pcm->channels == 2 ? pcm->samples[1] : pcm->samples[0];
            for (i = 0; i < pcm->length && n < max; i++, n++) {
                out[n * 2] = scale(l[i]);
                out[n * 2 + 1] = scale(r[i]);
            }
            if (i < pcm->length) {          /* output full: keep the rest */
                unsigned long k = 0;
                for (; i < pcm->length && k < CARRY_MAX; i++, k++) {
                    st->carry[k * 2] = scale(l[i]);
                    st->carry[k * 2 + 1] = scale(r[i]);
                }
                st->carry_pos = 0;
                st->carry_len = k;
                st->carry_rate = pcm->samplerate;
            }
        }
    }
    if (n >= max && status != AWPPC_ERR_DECODE) status = AWPPC_OK;

    aw_dc_flush(out, n * 4);            /* the sound, out to memory for the 68k */
    j->out_frames = n;
    j->samplerate = out_rate ? out_rate : st->rate;
    j->bitrate = st->bitrate;
    j->channels = st->channels;
    j->in_space = INBUF - remaining();
    return status;
}

HIDDEN long aw_gfx_main(struct AWPPCJob *j);

static long ppc_main(struct AWPPCJob *j);

static unsigned long aw_tb(void)
{
    unsigned long t;
    __asm__ volatile("mftb %0" : "=r"(t));
    return t;
}

HIDDEN long aw_ppc_main(struct AWPPCJob *j)
{
    long r;
    unsigned long t0 = aw_tb();
    aw_dc_flush(j, sizeof(*j));         /* the job as the 68k wrote it */
    r = ppc_main(j);
    if (j->cmd == AWPPC_CMD_DECODE || j->cmd == AWPPC_CMD_GFX_RENDER) {
        /* the PowerPC's own clock at the start and end of the work, so the
           68k can tell how busy the PowerPC really is */
        j->pad[4] = t0;
        j->pad[5] = aw_tb();
    }
    aw_dc_flush(j, sizeof(*j));         /* and the answers back to it */
    return r;
}

static long ppc_main(struct AWPPCJob *j)
{
    long status;

    j->version = AWPPC_VERSION;
    if (j->cmd >= AWPPC_CMD_GFX_INIT) {
        j->status = aw_gfx_main(j);
        return j->status;
    }
    j->heap_needed = sizeof(struct PState);
    j->out_frames = 0;
    j->in_taken = 0;

    if (j->heap_size < sizeof(struct PState) || !j->heap) {
        j->status = AWPPC_ERR_HEAP;
        return j->status;
    }
    st = (struct PState *)j->heap;

    switch (j->cmd) {
    case AWPPC_CMD_INIT:
        memset(st, 0, sizeof(*st));
        st->magic = PS_MAGIC;
        mad_start();
        j->in_space = INBUF;
        status = AWPPC_OK;
        break;
    case AWPPC_CMD_RESET:
        if (st->magic != PS_MAGIC) { status = AWPPC_ERR_CMD; break; }
        mad_stop();
        mad_start();
        j->in_space = INBUF;
        status = AWPPC_OK;
        break;
    case AWPPC_CMD_DECODE:
        if (st->magic != PS_MAGIC || !st->mad_ready) { status = AWPPC_ERR_CMD; break; }
        status = decode(j);
        break;
    default:
        status = AWPPC_ERR_CMD;
    }
    j->status = status;
    return status;
}
