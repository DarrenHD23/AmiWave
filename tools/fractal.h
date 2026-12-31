/*
 * DSP Fractal - the picture's sums, integers only and nothing of the Amiga in
 * them (dsp/fractaltest.c runs them on any machine).
 *
 * The DSP says for each point of a small grid how long z -> z*z + c took to
 * leave and |z|^2 there; that becomes one smooth number a point (0..65535,
 * 65535: never left). The window's pixels are drawn from two such grids, the
 * one before and the newest, blended in time and between the points, and a
 * table gives the colours: so the picture moves at the window's rate, not at
 * the DSP's.
 */
#ifndef AW_FRACTAL_H
#define AW_FRACTAL_H

#include "../src/tables.h"

#define GW_MAX   160            /* points a line: on-chip RAM (gendspjulia.py) */
#define GH_MAX   128
#define GW_MIN   48
#define TURNS    32             /* of 2 steps each */
#define INSIDE   65535
#define NLUT     1024           /* colours: a value >> 6 */

/* the DSP's job, as at data_input in gendspjulia.py */
struct FJob {
    ULONG seq, points, lines, turns;
    ULONG cx, cy, x, y, dxx, dxy, dyx, dyy;     /* IEEE floats */
    ULONG longs, out;
};

/* log2(v) * 256 */
static long log2q(ULONG v)
{
    long r = 15 * 256;
    int i;
    if (!v) return 0;
    while (v >= 65536) { v >>= 1; r += 256; }
    while (v < 32768) { v <<= 1; r -= 256; }
    for (i = 128; i; i >>= 1) {
        v = (v * v) >> 15;
        if (v >= 65536) { v >>= 1; r += i; }
    }
    return r;
}

/* v / 2^q as an IEEE float */
static ULONG ieee(LONG v, int q)
{
    ULONG s = 0, m = (ULONG)v;
    int e = 127 + 31 - q;
    if (!v) return 0;
    if (v < 0) { s = 0x80000000UL; m = 0 - m; }
    while (!(m & 0x80000000UL)) { m <<= 1; e--; }
    return s | (ULONG)e << 23 | ((m >> 8) & 0x7fffff);
}

/* the sine of a (65536 a turn), times 32767 */
static LONG fsin(ULONG a)
{
    int k = (a >> 8) & 255;
    LONG s = aw_sin_q15[k], t = aw_sin_q15[(k + 1) & 255];
    return s + (t - s) * (LONG)(a & 255) / 256;
}
#define fcos(a) fsin((a) + 16384)

/* fill in a job: a grid gw x gh (only its upper half is asked for), c on the
   edge of the Mandelbrot set's big heart at angle th, pushed out by push
   (4096: on the edge itself), the view turned by rot */
static void make_job(struct FJob *j, int gw, int gh, ULONG th, LONG push, ULONG rot)
{
    int small = gh < gw ? gh : gw;
    LONG d = (LONG)((27L << 20) / 10) / small;            /* Q20: 2.7 across the shorter side */
    LONG cx = fcos(th) / 2 - fcos(th * 2) / 4, cy = fsin(th) / 2 - fsin(th * 2) / 4;    /* Q15 */
    LONG dx = (d * (fcos(rot) >> 1)) >> 14, dy = (d * (fsin(rot) >> 1)) >> 14;
    j->points = gw - 2;
    j->lines = gh / 2 - 2;
    j->turns = TURNS - 2;
    j->longs = gw - 1;
    j->cx = ieee(cx * push, 27);
    j->cy = ieee(cy * push, 27);
    j->dxx = ieee(dx, 20);
    j->dxy = ieee(dy, 20);
    j->dyx = ieee(-dy, 20);
    j->dyy = ieee(dx, 20);
    /* the point before the first; the grid's middle is 0,0 (Q21: halves) */
    j->x = ieee(-(gw - 1) * dx + (gh - 1) * dy - 2 * dx, 21);
    j->y = ieee(-(gw - 1) * dy - (gh - 1) * dx - 2 * dy, 21);
}

static WORD f_frac[14 * 64];            /* |z|^2 -> how far past the edge it got, steps * 256 */
static UWORD f_curve[TURNS * 2 * 16 + 1];   /* steps * 16 -> value */

static void make_tables(void)
{
    int i;
    for (i = 0; i < 14 * 64; i++) {
        LONG l = (4 + (i >> 6)) * 256 + log2q(64 + (i & 63)) - 6 * 256;     /* log2 |z|^2, * 256 */
        f_frac[i] = (WORD)(log2q(l) - 10 * 256);                          /* log2 of (that / 4) */
    }
    for (i = 0; i <= TURNS * 2 * 16; i++)
        f_curve[i] = (UWORD)((log2q(24 + i) - log2q(24)) * 64000UL / (log2q(24 + TURNS * 2 * 16) - log2q(24)));
}

/* the DSP's answer -> values: the upper half, and the lower turned round */
static void take_grid(UWORD *g, const ULONG *in, int gw, int gh)
{
    int i, j;
    for (j = 0; j < gh / 2; j++) {
        const ULONG *m = in;
        const WORD *c = (const WORD *)(in + gw);
        UWORD *up = g + j * gw, *dn = g + gw * gh - 1 - j * gw;
        for (i = 0; i < gw; i++) {
            LONG left = *c++;
            ULONG bits = *m++;
            UWORD v = INSIDE;
            if (left >= 0) {
                LONG k = (LONG)(bits >> 17) - ((127 + 4) << 6), nu;
                if (k < 0) k = 0;
                if (k > 14 * 64 - 1) k = 14 * 64 - 1;
                nu = ((LONG)(TURNS - 2) - left) * 512 + 256 - f_frac[k];
                if (nu < 0) nu = 0;
                nu >>= 4;
                v = f_curve[nu > TURNS * 2 * 16 ? TURNS * 2 * 16 : nu];
            }
            *up++ = v;
            *dn-- = v;
        }
        in += gw + gw / 2;
    }
}

/* ---- colours ---- */

#define NTHEMES 6
#define NKEYS   6
static const char *const theme_name[NTHEMES] = { "AmiWave", "Fire", "Ocean", "Rainbow", "Copper", "Moonlight" };
static const UBYTE theme_key[NTHEMES][NKEYS][3] = {     /* round and round */
    { { 0x18, 0x10, 0x50 }, { 0x70, 0x20, 0xa0 }, { 0xf0, 0x40, 0x90 }, { 0xff, 0x9c, 0x1c }, { 0xff, 0xf0, 0xb0 }, { 0x30, 0x90, 0xe0 } },
    { { 0x20, 0x00, 0x00 }, { 0x90, 0x10, 0x00 }, { 0xf0, 0x50, 0x00 }, { 0xff, 0xb0, 0x10 }, { 0xff, 0xff, 0xb0 }, { 0xc0, 0x30, 0x00 } },
    { { 0x00, 0x10, 0x40 }, { 0x00, 0x40, 0x90 }, { 0x00, 0x90, 0xc8 }, { 0x50, 0xe0, 0xe0 }, { 0xf0, 0xff, 0xff }, { 0x10, 0x60, 0xb0 } },
    { { 0xff, 0x20, 0x20 }, { 0xff, 0xc0, 0x00 }, { 0x30, 0xe0, 0x30 }, { 0x00, 0xd0, 0xe0 }, { 0x30, 0x40, 0xff }, { 0xe0, 0x20, 0xe0 } },
    { { 0x30, 0x10, 0x20 }, { 0x90, 0x40, 0x28 }, { 0xe0, 0x90, 0x50 }, { 0xff, 0xe0, 0xb0 }, { 0x60, 0xa0, 0x90 }, { 0x20, 0x40, 0x50 } },
    { { 0x08, 0x08, 0x18 }, { 0x38, 0x40, 0x68 }, { 0x88, 0x98, 0xc0 }, { 0xf0, 0xf4, 0xff }, { 0x98, 0x90, 0xb8 }, { 0x30, 0x28, 0x50 } } };

/* the theme's colour at k (0..1023, round and round), brightness b (256: full) */
static ULONG theme_rgb(int theme, int k, int b)
{
    int u = (k & 1023) * NKEYS, s = u >> 10, f = u & 1023, i;
    const UBYTE *p = theme_key[theme][s], *q = theme_key[theme][(s + 1) % NKEYS];
    ULONG r = 0;
    for (i = 0; i < 3; i++) {
        int v = (p[i] + (q[i] - p[i]) * f / 1024) * b >> 8;
        r = r << 8 | (ULONG)(v > 255 ? 255 : v);
    }
    return r;
}

/* where in the theme and how bright value i of NLUT is. shift moves the
   colours along, pulse (0..256) is the beat: everything a little brighter */
static void shade(int i, int shift, int pulse, int *k, int *b)
{
    *k = (i * 5 / 2 + shift) & 1023;
    *b = 208 + pulse / 4;
    if (i < 256) *b = *b * (80 + i * 176 / 256) >> 8;            /* far out: darker */
    if (i > NLUT - 64) *b = *b * (NLUT - 1 - i) >> 6;            /* the inside: dark, */
    if (i == NLUT - 1) *b = pulse / 3;                          /* it glows on the beat */
}

/* ---- pixels ---- */

struct Frac {
    UWORD *was, *now;           /* the two grids */
    int gw, gh;
};

/* one line of the grid, t/256 of the way from the grid before to the newest */
static void blend_line(LONG *o, const struct Frac *f, int y, int t)
{
    const UWORD *a = f->was + y * f->gw, *b = f->now + y * f->gw;
    int i, n = f->gw;
    if (t >= 256) for (i = 0; i < n; i++) o[i] = b[i];
    else for (i = 0; i < n; i++) { LONG v = a[i]; o[i] = v + ((((LONG)b[i] - v) * t) >> 8); }
}

/* w x h pixels, each s x s of them the same. zoom: 4096 shows the whole grid,
   more: closer. Colours from lut4 to longs, or from lut1 to bytes. mod: pixels
   from line to line of the buffer. */
static void draw_pixels(const struct Frac *f, int t, LONG zoom, int w, int h, int s,
                        const ULONG *lut4, ULONG *pix4, const UBYTE *lut1, UBYTE *pix1, int mod)
{
    static LONG la[GW_MAX], lb[GW_MAX], r[GW_MAX + 1], d[GW_MAX + 1];
    LONG *a = la, *b = lb;
    int have = -2, x, y, i, gw = f->gw, nw = (w + s - 1) / s, nh = (h + s - 1) / s;
    /* 16.16 steps in the grid, and where the first pixel is */
    ULONG du = ((ULONG)(gw - 1) << 16) / nw, dv = ((ULONG)(f->gh - 1) << 16) / nh, u0, v0;
    du = (du >> 4) * 4096 / zoom << 4;
    dv = (dv >> 4) * 4096 / zoom << 4;
    u0 = (((ULONG)(gw - 1) << 16) - du * (nw - 1)) / 2;
    v0 = (((ULONG)(f->gh - 1) << 16) - dv * (nh - 1)) / 2;
    for (y = 0; y < nh; y++, v0 += dv) {
        int c = v0 >> 16, fy = (v0 >> 8) & 255, rows = h - y * s < s ? h - y * s : s;
        ULONG u = u0;
        if (c > f->gh - 2) { c = f->gh - 2; fy = 255; }
        if (c != have) {
            if (c == have + 1) { LONG *q = a; a = b; b = q; }
            else blend_line(a, f, c, t);
            blend_line(b, f, c + 1, t);
            have = c;
        }
        for (i = 0; i < gw; i++) r[i] = a[i] + (((b[i] - a[i]) * fy) >> 8);
        for (i = 0; i < gw - 1; i++) d[i] = r[i + 1] - r[i];
        d[gw - 1] = 0;
#define AT(u) ((r[(u) >> 16] + ((d[(u) >> 16] * (LONG)(((u) >> 8) & 255)) >> 8)) >> 6)
#define SPAN(P, LUT) \
        if (s == 1) for (x = w; x > 0; x--) { *P++ = LUT[AT(u)]; u += du; } \
        else if (s == 2) { \
            for (x = w >> 1; x > 0; x--) { P[0] = P[1] = LUT[AT(u)]; P += 2; u += du; } \
            if (w & 1) *P = LUT[AT(u)]; \
        } else for (x = w; x > 0; x -= s) { \
            int k = x < s ? x : s; \
            for (i = 0; i < k; i++) P[i] = LUT[AT(u)]; \
            P += k; u += du; \
        }
        if (pix4) {
            ULONG *p = pix4;
            SPAN(p, lut4)
            for (i = 1; i < rows; i++) memcpy(pix4 + i * mod, pix4, w * 4);
            pix4 += s * mod;
        } else {
            UBYTE *p = pix1;
            SPAN(p, lut1)
            for (i = 1; i < rows; i++) memcpy(pix1 + i * mod, pix1, w);
            pix1 += s * mod;
        }
    }
}

/* ---- the beat ---- */

struct Beat {
    LONG avg;                   /* the bass lately (about a second) */
    LONG pulse;                 /* 0..256: up at once on a beat, then down */
    LONG level;                 /* 0..256: the bass against its average */
    int since;
};

/* one bass level, 25 a second; 1: a beat */
static int beat_feed(struct Beat *b, LONG bass)
{
    int hit = 0;
    LONG l;
    b->since++;
    if (bass > 60 && b->since >= 6 && bass > b->avg + b->avg / 3) { hit = 1; b->since = 0; b->pulse = 256; }
    else b->pulse -= b->pulse * 5 / 32 + (b->pulse > 0);
    b->avg += (bass - b->avg + (bass > b->avg ? 23 : 0)) / 24;
    l = b->avg > 40 ? bass * 128 / b->avg : 0;
    if (l > 256) l = 256;
    b->level += (l - b->level) / 4;
    return hit;
}

#endif
