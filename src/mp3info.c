/*
 * AmiWave - MP3 length and seek points
 */
#include <string.h>
#include "mp3info.h"

static const unsigned short br_v1l3[16] = {0, 32, 40, 48, 56, 64, 80, 96, 112, 128, 160, 192, 224, 256, 320, 0};
static const unsigned short br_v2l3[16] = {0, 8, 16, 24, 32, 40, 48, 56, 64, 80, 96, 112, 128, 144, 160, 0};
static const unsigned short br_v1l2[16] = {0, 32, 48, 56, 64, 80, 96, 112, 128, 160, 192, 224, 256, 320, 384, 0};
static const unsigned short sr_v1[3] = {44100, 48000, 32000};

static unsigned long be32(const unsigned char *p)
{
    return ((unsigned long)p[0] << 24) | ((unsigned long)p[1] << 16) | ((unsigned long)p[2] << 8) | p[3];
}

struct Hdr { int ver, layer, mono, br, sr, spf, size; };   /* ver: 1, 2 or 25 */

static int parse_hdr(const unsigned char *p, struct Hdr *h)
{
    int vb, lb, bi, si, pad;
    if (p[0] != 0xff || (p[1] & 0xe0) != 0xe0) return 0;
    vb = (p[1] >> 3) & 3;
    lb = (p[1] >> 1) & 3;
    bi = p[2] >> 4;
    si = (p[2] >> 2) & 3;
    pad = (p[2] >> 1) & 1;
    if (vb == 1 || lb == 0 || bi == 0 || bi == 15 || si == 3) return 0;
    h->ver = vb == 3 ? 1 : vb == 2 ? 2 : 25;
    h->layer = 4 - lb;
    h->mono = (p[3] >> 6) == 3;
    h->sr = sr_v1[si] >> (h->ver == 1 ? 0 : h->ver == 2 ? 1 : 2);
    if (h->layer == 3) h->br = (h->ver == 1 ? br_v1l3[bi] : br_v2l3[bi]) * 1000;
    else if (h->layer == 2) h->br = (h->ver == 1 ? br_v1l2[bi] : br_v2l3[bi]) * 1000;
    else return 0;                                    /* layer I: not for us */
    h->spf = h->layer == 3 && h->ver != 1 ? 576 : 1152;
    h->size = h->spf / 8 * h->br / h->sr + pad;
    return h->size > 4;
}

int mp3_info(struct Mp3Info *mi, const unsigned char *buf, long len, unsigned long total)
{
    long i;
    struct Hdr h, h2;
    memset(mi, 0, sizeof(*mi));
    mi->bytes = total;

    /* first header followed by a second valid one */
    for (i = 0; i + 4 <= len; i++) {
        if (!parse_hdr(buf + i, &h)) continue;
        if (i + h.size + 4 <= len && !parse_hdr(buf + i + h.size, &h2)) continue;
        break;
    }
    if (i + 4 > len) return 0;
    mi->first = i;
    mi->bitrate = h.br;
    mi->samplerate = h.sr;
    mi->layer = h.layer;

    {
        /* Xing / Info sits after the side information */
        long side = h.ver == 1 ? (h.mono ? 17 : 32) : (h.mono ? 9 : 17);
        const unsigned char *x = buf + i + 4 + side;
        const unsigned char *v = buf + i + 4 + 32;
        if (x + 120 <= buf + len && (!memcmp(x, "Xing", 4) || !memcmp(x, "Info", 4))) {
            unsigned long flags = be32(x + 4), frames = 0, bytes = 0;
            const unsigned char *q = x + 8;
            if (flags & 1) { frames = be32(q); q += 4; }
            if (flags & 2) { bytes = be32(q); q += 4; }
            if (flags & 4) { memcpy(mi->toc, q, 100); mi->has_toc = 1; }
            if (bytes && bytes <= total) mi->bytes = bytes;
            if (frames && h.sr) {
                mi->duration_ms = (unsigned long)((unsigned long long)frames * h.spf * 1000 / h.sr);
                return 1;
            }
        } else if (v + 26 <= buf + len && !memcmp(v, "VBRI", 4)) {
            unsigned long bytes = be32(v + 10), frames = be32(v + 14);
            if (bytes && bytes <= total) mi->bytes = bytes;
            if (frames && h.sr) {
                mi->duration_ms = (unsigned long)((unsigned long long)frames * h.spf * 1000 / h.sr);
                return 1;
            }
        }
    }
    if (h.br)
        mi->duration_ms = (unsigned long)((unsigned long long)(total - i) * 8000 / h.br);
    return 1;
}

unsigned long mp3_seek_offset(const struct Mp3Info *mi, int pm)
{
    unsigned long off;
    if (pm <= 0) return 0;
    if (pm >= 1000) pm = 999;
    if (mi->has_toc) {
        int a = pm / 10, f = pm % 10;
        unsigned long fa = mi->toc[a], fb = a < 99 ? mi->toc[a + 1] : 256;
        unsigned long t = fa * 10 + (fb - fa) * f;           /* /2560 */
        off = (unsigned long)((unsigned long long)t * mi->bytes / 2560);
    } else
        off = mi->first + (unsigned long)((unsigned long long)(mi->bytes - mi->first) * pm / 1000);
    return off;
}
