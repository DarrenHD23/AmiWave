/*
 * AmiWave - the compressed data for the ZZ9000's decoders (see cardin.h)
 */
#include <exec/types.h>
#include <exec/memory.h>
#include <proto/exec.h>
#include <string.h>

#include "cardin.h"
#include "zz9k.h"
#include "shared.h"

#define PAGE_MAX  65307L        /* the largest Ogg page */
#define SEEK_BACK (32L * 1024)

static ULONG be24(const UBYTE *p) { return ((ULONG)p[0] << 16) | ((ULONG)p[1] << 8) | p[2]; }
static ULONG le32(const UBYTE *p) { return ((ULONG)p[3] << 24) | ((ULONG)p[2] << 16) | ((ULONG)p[1] << 8) | p[0]; }
static void put_le32(UBYTE *p, ULONG v) { p[0] = (UBYTE)v; p[1] = (UBYTE)(v >> 8); p[2] = (UBYTE)(v >> 16); p[3] = (UBYTE)(v >> 24); }

static LONG raw(struct CardIn *in, UBYTE *buf, LONG len, ULONG sigmask, int wait)
{
    LONG n = src_poll(in->src, buf, len, sigmask, wait);
    if (n > 0) in->pos += n;
    return n;
}

static void go(struct CardIn *in, LONG off)
{
    src_seek_to(in->src, off);
    in->pos = off;
    in->more = 0;
}

/* files: as much of len as there is from off on */
static LONG read_at(struct CardIn *in, LONG off, UBYTE *buf, LONG len)
{
    LONG got = 0, n;
    if (src_seek_to(in->src, off) != 0) return 0;
    while (got < len && (n = src_read(in->src, buf + got, len - got, 0)) > 0) got += n;
    return got;
}

static LONG part(LONG start, LONG end, int permille)
{
    return start + (LONG)((unsigned long long)(end - start) * permille / 1000);
}

/* ---- FLAC ------------------------------------------------------------- */

struct FlacFrame {
    unsigned long long number;      /* of the frame, or of its first sample */
    ULONG blocksize;
    int   variable;
};

static UBYTE crc8(const UBYTE *p, LONG n)
{
    UBYTE c = 0;
    int b;
    while (n-- > 0) {
        c ^= *p++;
        for (b = 0; b < 8; b++) c = (c & 0x80) ? (UBYTE)((c << 1) ^ 7) : (UBYTE)(c << 1);
    }
    return c;
}

/* is there a frame header at p? (at least 16 bytes) */
static int flac_frame(const UBYTE *p, struct FlacFrame *f)
{
    int bs = p[2] >> 4, rate = p[2] & 15, extra = 0, n = 5, i;
    UBYTE b = p[4];
    if (p[0] != 0xFF || (p[1] & 0xFE) != 0xF8) return 0;
    if (!bs || rate == 15 || (p[3] >> 4) > 10 || (p[3] & 1)) return 0;
    f->variable = p[1] & 1;
    if (b < 0x80) f->number = b;
    else {
        while (extra < 7 && (b & (0x80 >> extra))) extra++;
        if (extra < 2 || extra > 7) return 0;
        f->number = extra >= 7 ? 0 : b & (0x7F >> extra);
        extra--;
    }
    for (i = 0; i < extra; i++) {
        if ((p[n] & 0xC0) != 0x80) return 0;
        f->number = (f->number << 6) | (p[n++] & 0x3F);
    }
    if (bs == 1) f->blocksize = 192;
    else if (bs <= 5) f->blocksize = 576UL << (bs - 2);
    else if (bs == 6) f->blocksize = (ULONG)p[n++] + 1;
    else if (bs == 7) { f->blocksize = (((ULONG)p[n] << 8) | p[n + 1]) + 1; n += 2; }
    else f->blocksize = 256UL << (bs - 8);
    if (rate == 12) n++;
    else if (rate > 12) n += 2;
    return crc8(p, n) == p[n];
}

/* the first frame in the buffer that another one follows: a header alone
   could be chance, two with the right numbers aren't */
static LONG flac_find(const UBYTE *b, LONG len, struct FlacFrame *f)
{
    LONG i, k;
    struct FlacFrame g;
    for (i = 0; i + 16 <= len; i++) {
        if (b[i] != 0xFF || !flac_frame(b + i, f)) continue;
        for (k = i + 6; k + 16 <= len; k++)
            if (b[k] == 0xFF && flac_frame(b + k, &g) && g.variable == f->variable &&
                g.number == f->number + (f->variable ? f->blocksize : 1))
                return i;
    }
    return -1;
}

static void flac_open(struct CardIn *in)
{
    const UBYTE *si = in->head + 8;
    struct Source *s = in->src;
    in->rate = be24(si + 10) >> 4;
    in->bits = (((si[12] & 1) << 4) | (si[13] >> 4)) + 1;
    in->total = ((unsigned long long)(si[13] & 15) << 32) |
                ((ULONG)si[14] << 24) | be24(si + 15);
    if (s->is_net || !in->rate) return;
    if (in->total) in->duration_ms = (ULONG)(in->total * 1000 / in->rate);
    /* past the other metadata blocks */
    {
        LONG off = s->audio_start + 42;
        UBYTE h[4];
        int last = in->head[4] & 0x80;
        while (!last && off < s->audio_end) {
            if (read_at(in, off, h, 4) != 4) break;
            last = h[0] & 0x80;
            off += 4 + (LONG)be24(h + 1);
        }
        in->audio_off = off;
        in->seekable = last && in->duration_ms && off < s->audio_end;
    }
    go(in, s->audio_start + 42);
}

static ULONG flac_seek(struct CardIn *in, int permille)
{
    LONG off = part(in->audio_off, in->src->audio_end, permille), at;
    unsigned long long start = 0, left;
    struct FlacFrame f;
    UBYTE *si = in->head + 8;

    for (;; off -= SEEK_BACK) {
        if (off <= in->audio_off) { off = in->audio_off; start = 0; break; }
        at = flac_find(in->page, read_at(in, off, in->page, PAGE_MAX), &f);
        if (at < 0) continue;
        start = f.variable ? f.number : f.number * (((ULONG)si[2] << 8) | si[3]);
        if (start < in->total) { off += at; break; }
    }
    /* a stream that starts here: STREAMINFO alone, with what is left */
    left = in->total - start;
    in->head[4] |= 0x80;
    si[13] = (UBYTE)((si[13] & 0xF0) | (UBYTE)(left >> 32));
    si[14] = (UBYTE)(left >> 24);
    si[15] = (UBYTE)(left >> 16);
    si[16] = (UBYTE)(left >> 8);
    si[17] = (UBYTE)left;
    in->headlen = 42;
    in->headpos = 0;
    go(in, off);
    return (ULONG)(start * 1000 / in->rate);
}

/* ---- Ogg -------------------------------------------------------------- */

static ULONG ogg_crc(const UBYTE *p, LONG n)
{
    static ULONG tab[256];
    ULONG c = 0;
    if (!tab[1]) {
        int i, b;
        for (i = 0; i < 256; i++) {
            ULONG r = (ULONG)i << 24;
            for (b = 0; b < 8; b++) r = (r & 0x80000000UL) ? (r << 1) ^ 0x04c11db7UL : r << 1;
            tab[i] = r;
        }
    }
    while (n-- > 0) c = (c << 8) ^ tab[((c >> 24) ^ *p++) & 255];
    return c;
}

/* where the page's last packet ends, in samples; -1: none ends on it */
static long long granule(const UBYTE *page)
{
    return (long long)(((unsigned long long)le32(page + 10) << 32) | le32(page + 6));
}

static void put_crc(UBYTE *page, LONG n)
{
    put_le32(page + 22, 0);
    put_le32(page + 22, ogg_crc(page, n));
}

/* gets a whole page into in->page. 1, or as src_poll */
static LONG page_fill(struct CardIn *in, ULONG sigmask, int wait)
{
    UBYTE *p = in->page;
    int bad = 0;
    if (!in->plen && in->more) {
        memmove(p, p + in->moreat, in->more);
        in->plen = in->more;
        in->more = 0;
    }
    for (;;) {
        LONG need = 27, n;
        if (bad || (in->plen >= 4 && memcmp(p, "OggS", 4) != 0)) {
            bad = 0;
            for (n = 1; n < in->plen && p[n] != 'O'; n++) ;
            in->plen -= n;
            memmove(p, p + n, in->plen);
            continue;
        }
        if (in->plen >= 27) {
            need += p[26];
            if (in->plen >= need) {
                int i;
                for (i = 0; i < p[26]; i++) need += p[27 + i];
                if (in->plen > need) {              /* left from a damaged page */
                    in->more = in->plen - need;
                    in->moreat = need;
                    in->plen = need;
                }
                if (in->plen == need) {
                    ULONG crc = le32(p + 22);
                    put_crc(p, need);
                    if (le32(p + 22) == crc) return 1;
                    /* a stream cut off in mid-page: the next may begin in here */
                    put_le32(p + 22, crc);
                    in->plen += in->more;
                    in->more = 0;
                    bad = 1;
                    continue;
                }
            }
        } else if (in->plen < 4) need = 4;
        n = raw(in, p + in->plen, need - in->plen, sigmask, wait);
        if (n <= 0) return n;
        in->plen += n;
    }
}

/* the next page the card should see. 1, CARDIN_NEWLINK, or as src_poll */
static LONG next_page(struct CardIn *in, ULONG sigmask, int wait)
{
    UBYTE *p = in->page;
    for (;; in->plen = 0) {
        const UBYTE *body;
        int bos, vorbis, i;
        if (!in->held) {
            LONG n = page_fill(in, sigmask, wait);
            if (n != 1) return n;
        }
        in->held = 0;
        body = p + 27 + p[26];
        bos = p[5] & 2;
        vorbis = bos && p + in->plen >= body + 16 && memcmp(body, "\001vorbis", 7) == 0;
        if (!in->inlink) {
            if (!vorbis) {
                if (bos || in->links) continue;
                aw_strlcpy(in->src->error, "This Ogg stream is not Vorbis", sizeof(in->src->error));
                return SRC_ERR;
            }
            in->inlink = 1;
            in->links++;
            in->serial = le32(p + 14);
            in->rate = le32(body + 12);
            in->packets = 0;
            in->renum = 0;
        } else if (bos) {
            if (!vorbis || in->packets < 3) continue;     /* multiplexed with ours */
            in->held = 1;
            in->inlink = 0;
            return CARDIN_NEWLINK;
        } else if (le32(p + 14) != in->serial)
            continue;

        if (in->packets < 3)
            for (i = 0; i < p[26]; i++) if (p[27 + i] < 255) in->packets++;
        if (in->renum && le32(p + 18) != in->pageno + 1) {
            /* the card checks that no page is missing */
            put_le32(p + 18, in->pageno + 1);
            put_crc(p, in->plen);
        }
        in->pageno = le32(p + 18);
        in->pout = 0;
        in->ready = 1;
        return 1;
    }
}

/* the length: the position of the last page, if that is our stream's */
static void ogg_length(struct CardIn *in)
{
    struct Source *s = in->src;
    LONG start = s->audio_end - 65536L, n, i;
    UBYTE *b;
    if (!in->rate || !(b = AllocVec(65536, MEMF_ANY))) return;
    if (start < s->audio_start) start = s->audio_start;
    n = read_at(in, start, b, s->audio_end - start);
    for (i = n - 27; i >= 0; i--) {
        if (b[i] != 'O' || memcmp(b + i, "OggS", 5) != 0) continue;     /* and version 0 */
        if (le32(b + i + 14) != in->serial) break;
        if (granule(b + i) > 0) {
            in->duration_ms = (ULONG)((unsigned long long)granule(b + i) * 1000 / in->rate);
            in->seekable = 1;
            break;
        }
    }
    FreeVec(b);
    src_seek_to(s, in->pos);
}

static ULONG ogg_seek(struct CardIn *in, int permille)
{
    struct Source *s = in->src;
    LONG off = part(s->audio_start, s->audio_end, permille);
    long long at = 0;

    in->jump = -1;
    for (; off > s->audio_start && in->jump < 0; off -= SEEK_BACK) {
        go(in, off);
        /* a page whose position is known, then one that starts a packet */
        for (at = 0, in->plen = 0; page_fill(in, 0, 1) == 1; in->plen = 0) {
            const UBYTE *p = in->page;
            if (le32(p + 14) != in->serial) continue;
            if (at > 0 && !(p[5] & 1)) { in->jump = in->pos - in->more - in->plen; break; }
            if (granule(p) > 0) at = granule(p);
        }
    }
    if (in->jump < 0) at = 0;
    /* the decoder needs the headers first */
    go(in, s->audio_start);
    in->plen = in->ready = in->held = in->newlink = in->inlink = 0;
    return (ULONG)((unsigned long long)at * 1000 / in->rate);
}

static LONG ogg_read(struct CardIn *in, UBYTE *buf, LONG len, ULONG sigmask, int wait)
{
    LONG got = 0, n;
    if (in->newlink) { in->newlink = 0; return CARDIN_NEWLINK; }
    for (;;) {
        if (in->ready) {
            n = in->plen - in->pout;
            if (n > len - got) n = len - got;
            memcpy(buf + got, in->page + in->pout, n);
            got += n;
            in->pout += n;
            if (in->pout < in->plen) return got;
            in->plen = in->ready = 0;
            if (in->jump >= 0 && in->packets >= 3) {
                go(in, in->jump);
                in->jump = -1;
                in->renum = 1;
            }
            if (got == len) return got;
        }
        n = next_page(in, sigmask, wait && !got);
        if (n == 1) continue;
        if (!got) return n;
        if (n == CARDIN_NEWLINK) in->newlink = 1;
        return got;
    }
}

/* ----------------------------------------------------------------------- */

int cardin_open(struct CardIn *in, struct Source *src, ULONG sigmask)
{
    LONG want = 4, n;
    memset(in, 0, sizeof(*in));
    in->src = src;
    in->codec = ZZ9K_CODEC_MP3;
    in->jump = -1;
    in->pos = src->audio_start;
    while (in->headlen < want) {
        n = raw(in, in->head + in->headlen, want - in->headlen, sigmask, 1);
        if (n < 0) return n;
        if (n == 0) return 1;                       /* too short to be anything */
        in->headlen += n;
        if (in->headlen == 4 && memcmp(in->head, "fLaC", 4) == 0) { in->codec = ZZ9K_CODEC_FLAC; want = 42; }
    }
    if (memcmp(in->head, "OggS", 4) == 0) in->codec = ZZ9K_CODEC_VORBIS;
    if (in->codec == ZZ9K_CODEC_MP3) return 1;

    in->page = AllocVec(PAGE_MAX, MEMF_ANY);
    if (!in->page) { aw_strlcpy(src->error, "Out of memory", sizeof(src->error)); return SRC_ERR; }
    if (in->codec == ZZ9K_CODEC_FLAC) { flac_open(in); return 1; }

    memcpy(in->page, in->head, 4);
    in->plen = 4;
    in->headlen = 0;
    n = next_page(in, sigmask, 1);
    if (n != 1) {
        if (n == SRC_EOF) { aw_strlcpy(src->error, "This Ogg file is damaged", sizeof(src->error)); n = SRC_ERR; }
        return n;
    }
    if (!src->is_net) ogg_length(in);
    return 1;
}

void cardin_close(struct CardIn *in)
{
    if (in->page) FreeVec(in->page);
    in->page = NULL;
}

LONG cardin_read(struct CardIn *in, UBYTE *buf, LONG len, ULONG sigmask, int wait)
{
    if (in->headpos < in->headlen) {
        LONG n = in->headlen - in->headpos;
        if (n > len) n = len;
        memcpy(buf, in->head + in->headpos, n);
        in->headpos += n;
        return n;
    }
    if (in->codec == ZZ9K_CODEC_VORBIS) return ogg_read(in, buf, len, sigmask, wait);
    return raw(in, buf, len, sigmask, wait);
}

ULONG cardin_seek(struct CardIn *in, int permille)
{
    return in->codec == ZZ9K_CODEC_FLAC ? flac_seek(in, permille) : ogg_seek(in, permille);
}

void cardin_moved(struct CardIn *in) { in->headlen = in->headpos = 0; }
