/*
 * AmiWave - a small inflate (raw DEFLATE, RFC 1951) for the Winamp skin
 * archives (.wsz files are ZIP archives). Whole-buffer in, whole-buffer out;
 * written for size and plain C, in the manner of tinf.
 */
#include "inflate.h"

struct tree { unsigned short counts[16], syms[288]; };

struct st {
    const unsigned char *src, *send;
    unsigned char *dst, *dbeg, *dend;
    unsigned long tag;
    int bits, err;
};

static int getbit(struct st *s)
{
    int b;
    if (!s->bits) {
        if (s->src >= s->send) { s->err = 1; return 0; }
        s->tag = *s->src++;
        s->bits = 8;
    }
    b = (int)(s->tag & 1);
    s->tag >>= 1;
    s->bits--;
    return b;
}

static unsigned getbits(struct st *s, int n, unsigned base)
{
    unsigned v = 0;
    int i;
    for (i = 0; i < n; i++) v |= (unsigned)getbit(s) << i;
    return v + base;
}

static void build(struct tree *t, const unsigned char *lens, int n)
{
    unsigned short offs[16];
    int i;
    unsigned sum = 0;
    for (i = 0; i < 16; i++) t->counts[i] = 0;
    for (i = 0; i < n; i++) t->counts[lens[i]]++;
    t->counts[0] = 0;
    for (i = 0; i < 16; i++) { offs[i] = (unsigned short)sum; sum += t->counts[i]; }
    for (i = 0; i < n; i++) if (lens[i]) t->syms[offs[lens[i]]++] = (unsigned short)i;
}

static int decsym(struct st *s, const struct tree *t)
{
    int sum = 0, cur = 0, len = 0;
    do {
        cur = 2 * cur + getbit(s);
        if (++len > 15) { s->err = 1; return 0; }
        sum += t->counts[len];
        cur -= t->counts[len];
    } while (cur >= 0);
    sum += cur;
    if (sum < 0 || sum >= 288) { s->err = 1; return 0; }
    return t->syms[sum];
}

static const unsigned short lbase[29] = { 3,4,5,6,7,8,9,10,11,13,15,17,19,23,27,31,35,43,51,59,67,83,99,115,131,163,195,227,258 };
static const unsigned char lbits[29] = { 0,0,0,0,0,0,0,0,1,1,1,1,2,2,2,2,3,3,3,3,4,4,4,4,5,5,5,5,0 };
static const unsigned short dbase[30] = { 1,2,3,4,5,7,9,13,17,25,33,49,65,97,129,193,257,385,513,769,1025,1537,2049,3073,4097,6145,8193,12289,16385,24577 };
static const unsigned char dbits[30] = { 0,0,0,0,1,1,2,2,3,3,4,4,5,5,6,6,7,7,8,8,9,9,10,10,11,11,12,12,13,13 };

static int block(struct st *s, const struct tree *lt, const struct tree *dt)
{
    for (;;) {
        int sym = decsym(s, lt);
        if (s->err) return -1;
        if (sym < 256) {
            if (s->dst >= s->dend) return -1;
            *s->dst++ = (unsigned char)sym;
        } else if (sym == 256) {
            return 0;
        } else {
            unsigned len, dist;
            int d;
            sym -= 257;
            if (sym >= 29) return -1;
            len = getbits(s, lbits[sym], lbase[sym]);
            d = decsym(s, dt);
            if (s->err || d >= 30) return -1;
            dist = getbits(s, dbits[d], dbase[d]);
            if (dist > (unsigned long)(s->dst - s->dbeg) || len > (unsigned long)(s->dend - s->dst)) return -1;
            while (len--) { *s->dst = s->dst[-(long)dist]; s->dst++; }
        }
    }
}

static int dynamic(struct st *s, struct tree *lt, struct tree *dt)
{
    static const unsigned char order[19] = { 16,17,18,0,8,7,9,6,10,5,11,4,12,3,13,2,14,1,15 };
    unsigned char lens[288 + 32];
    struct tree ct;
    unsigned hlit = getbits(s, 5, 257), hdist = getbits(s, 5, 1), hclen = getbits(s, 4, 4), i, n;
    if (hlit > 286 || hdist > 30) return -1;
    for (i = 0; i < 19; i++) lens[i] = 0;
    for (i = 0; i < hclen; i++) lens[order[i]] = (unsigned char)getbits(s, 3, 0);
    build(&ct, lens, 19);
    for (n = 0; n < hlit + hdist; ) {
        int sym = decsym(s, &ct), rep;
        unsigned char prev;
        if (s->err) return -1;
        switch (sym) {
        case 16:
            if (!n) return -1;
            prev = lens[n - 1];
            rep = (int)getbits(s, 2, 3);
            break;
        case 17: prev = 0; rep = (int)getbits(s, 3, 3); break;
        case 18: prev = 0; rep = (int)getbits(s, 7, 11); break;
        default: prev = (unsigned char)sym; rep = 1; break;
        }
        if (n + rep > hlit + hdist) return -1;
        while (rep--) lens[n++] = prev;
    }
    build(lt, lens, (int)hlit);
    build(dt, lens + hlit, (int)hdist);
    return block(s, lt, dt);
}

long aw_inflate(unsigned char *dst, unsigned long dlen, const unsigned char *src, unsigned long slen)
{
    struct st s;
    static struct tree lt, dt;
    int final;
    s.src = src; s.send = src + slen;
    s.dst = s.dbeg = dst; s.dend = dst + dlen;
    s.bits = 0; s.tag = 0; s.err = 0;
    do {
        int type, r;
        final = getbit(&s);
        type = (int)getbits(&s, 2, 0);
        if (s.err) return -1;
        if (type == 0) {                    /* stored */
            unsigned len, nlen;
            s.bits = 0;
            if (s.send - s.src < 4) return -1;
            len = s.src[0] | (s.src[1] << 8);
            nlen = s.src[2] | (s.src[3] << 8);
            s.src += 4;
            if ((len ^ 0xffffu) != nlen || (unsigned long)(s.send - s.src) < len ||
                (unsigned long)(s.dend - s.dst) < len) return -1;
            while (len--) *s.dst++ = *s.src++;
            r = 0;
        } else if (type == 1) {             /* fixed codes */
            unsigned char lens[288];
            int i;
            for (i = 0; i < 144; i++) lens[i] = 8;
            for (; i < 256; i++) lens[i] = 9;
            for (; i < 280; i++) lens[i] = 7;
            for (; i < 288; i++) lens[i] = 8;
            build(&lt, lens, 288);
            for (i = 0; i < 30; i++) lens[i] = 5;
            build(&dt, lens, 30);
            r = block(&s, &lt, &dt);
        } else if (type == 2) {
            r = dynamic(&s, &lt, &dt);
        } else return -1;
        if (r || s.err) return -1;
    } while (!final);
    return (long)(s.dst - s.dbeg);
}
