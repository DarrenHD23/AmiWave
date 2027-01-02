/*
 * The Fractals (DSP Fractal, ARM Fractal, 68k Fractal) - the picture's sums,
 * integers only and nothing of the Amiga in them (dsp/fractaltest.c runs them
 * on any machine).
 *
 * The DSP (or fractalcalc.h, on the 68k and the ARM) says for each point of a
 * small grid how long it took to leave and |z|^2 there; that becomes one
 * smooth number a point (0..65535, 65535: never left). The window's pixels
 * are drawn from two such grids, the one before and the newest, blended in
 * time and between the points, moved and zoomed to where the view is by now,
 * and a table gives the colours: so the picture moves at the window's rate,
 * not at the DSP's.
 */
#ifndef AW_FRACTAL_H
#define AW_FRACTAL_H

#include "../src/tables.h"

#pragma GCC diagnostic ignored "-Wunused-function"      /* not every program uses all of it */
#pragma GCC diagnostic ignored "-Wunused-variable"
#pragma GCC diagnostic ignored "-Wunused-const-variable"

#ifndef GW_MAX
#define GW_MAX   160            /* points a line: on-chip RAM (gendspjulia.py) */
#define GH_MAX   128
#endif
#define GW_MIN   48
#define TURNS_MAX 120
#define INSIDE   65535
#define NLUT     1024           /* colours: a value >> 6 */

/* the formulas, as KERNELS in gendspjulia.py */
enum { K_QUAD, K_TRICORN, K_SHIP, K_CELTIC, K_BUFFALO, K_HEART, K_PERPSHIP, K_CUBIC, K_QUARTIC, K_QUINTIC, K_PHOENIX,
       K_BARNSLEY1, K_BARNSLEY2, K_NEWTON };

/* a job, as at data_input in gendspjulia.py */
struct FJob {
    ULONG seq, points, lines, turns;
    ULONG cx, cy, x, y, dxx, dxy, dyx, dyy;     /* IEEE floats */
    ULONG longs, kind, out;
};
#define FJOB_LONGS 15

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

/* and back */
static LONG unieee(ULONG b, int q)
{
    int e = (int)(b >> 23 & 255) - 127 - 23 + q;
    LONG m = (LONG)((b & 0x7fffff) | 0x800000);
    if (!(b << 1) || e < -24) return 0;
    m = e >= 0 ? m << (e > 7 ? 7 : e) : m >> -e;
    return b >> 31 ? -m : m;
}

/* the sine of a (65536 a turn), times 32767 */
static LONG fsin(ULONG a)
{
    int k = (a >> 8) & 255;
    LONG s = aw_sin_q15[k], t = aw_sin_q15[(k + 1) & 255];
    return s + (t - s) * (LONG)(a & 255) / 256;
}
#define fcos(a) fsin((a) + 16384)

/* ---- the types ----------------------------------------------------------- */

#define Q28(v) ((LONG)((v) * 268435456.0))      /* (constants only: worked out by the compiler) */
#define F_POINT  1              /* c is the point: the whole set, flown into */
#define F_SYM    2              /* looks the same turned by half (while 0,0 is in the middle) */
#define F_TURN   4              /* turns slowly */
#define F_HEART  8              /* c travels round the Mandelbrot set's big heart */

struct FSpot { LONG x, y; int deep; };          /* somewhere to fly to, and how far: octaves * 16 */
struct FType {
    const char *name;
    UBYTE kernel, flags, turns, dens;           /* dens: how close the colours follow each other */
    LONG cx, cy, r;                             /* c, and how far it wanders; F_POINT: the middle at first */
    LONG h;                                     /* the view's height at first */
    int deep;                                   /* how far to zoom in, octaves * 16 */
    struct FSpot spot[4];
};

#define J(n, k, f, x, y, r, h, d) { n, k, f, 32, 10, Q28(x), Q28(y), Q28(r), Q28(h), d, { { 0, 0, 0 } } }
#define JK(n, k, f, x, y, r, h, d) { n, k, f, 44, 10, Q28(x), Q28(y), Q28(r), Q28(h), d, { { 0, 0, 0 } } }
#define SP(x, y, d) { Q28(x), Q28(y), d }
static const struct FType ftype[] = {
    J("Julia Voyage",    K_QUAD, F_SYM | F_TURN | F_HEART, 0, 0, 0, 2.6, 20),
    J("Douady's Rabbit", K_QUAD, F_SYM | F_TURN, -0.123, 0.745, 0.02, 2.5, 28),
    J("Dendrite",        K_QUAD, F_SYM | F_TURN, 0.0, 1.0, 0.03, 2.6, 32),
    J("San Marco",       K_QUAD, F_SYM | F_TURN, -0.75, 0.02, 0.03, 2.4, 32),
    J("Spiral Galaxy",   K_QUAD, F_SYM | F_TURN, -0.7269, 0.1889, 0.012, 2.4, 40),
    J("Dragon",          K_QUAD, F_SYM | F_TURN, -0.8, 0.156, 0.015, 2.4, 40),
    J("Golden Swirl",    K_QUAD, F_SYM | F_TURN, 0.285, 0.01, 0.01, 2.5, 32),
    JK("Serpent",        K_TRICORN, F_SYM | F_TURN, -0.765, -0.101, 0.03, 2.8, 24),
    JK("Ship's Mast",    K_SHIP, F_SYM, 0.625, -0.962, 0.02, 3.0, 24),
    JK("Celtic Beads",   K_CELTIC, F_SYM | F_TURN, -0.29, -0.62, 0.04, 2.9, 24),
    JK("Snow Cross",     K_BUFFALO, F_SYM | F_TURN, -0.915, 0.134, 0.03, 3.4, 28),
    JK("Crown",          K_HEART, 0, -0.81, 0.163, 0.04, 2.8, 24),
    JK("Arrowhead",      K_PERPSHIP, 0, 0.263, 0.601, 0.03, 2.8, 24),
    JK("Triskelion",     K_CUBIC, F_TURN, 0.559, 0.195, 0.04, 2.6, 28),
    JK("Pinwheel",       K_QUARTIC, F_SYM | F_TURN, 0.047, 0.778, 0.04, 2.5, 28),
    JK("Starfish",       K_QUINTIC, F_TURN, 0.714, 0.32, 0.04, 2.5, 28),
    JK("Phoenix",        K_PHOENIX, F_TURN, 0.502, -0.99, 0.03, 2.9, 24),
    JK("Stained Glass",  K_BARNSLEY1, F_TURN, -1.081, -0.214, 0.03, 2.8, 24),
    JK("Flower Chain",   K_BARNSLEY2, F_TURN, 1.02, 1.181, 0.03, 2.8, 24),
    { "Newton's Lace",   K_NEWTON, F_TURN, 32, 14, 0, 0, Q28(0.13), Q28(3.0), 48, { { 0, 0, 0 } } },
    { "Mandelbrot",      K_QUAD, F_POINT, 32, 16, Q28(-0.65), 0, 0, Q28(2.5), 0,
      { SP(-0.7453, 0.1127, 128), SP(0.2823, 0.01, 96), SP(-1.40254, 0.00183, 112), SP(-0.0885, 0.6545, 112) } },
    { "Cubic Set",       K_CUBIC, F_POINT, 44, 14, 0, 0, 0, Q28(2.8), 0,
      { SP(-0.54321, -0.63165, 104), SP(0.24177, 0.7456, 104) } },
    { "Quartic Set",     K_QUARTIC, F_POINT, 40, 14, Q28(-0.1), 0, 0, Q28(2.6), 0,
      { SP(-0.90292, 0.19361, 104), SP(0.68695, 0.80518, 104) } },
    { "Quintic Set",     K_QUINTIC, F_POINT, 40, 14, 0, 0, 0, Q28(2.5), 0,
      { SP(-0.58351, -0.8161, 104), SP(0.82273, 0.74817, 104) } },
    { "Tricorn",         K_TRICORN, F_POINT, 44, 16, 0, 0, 0, Q28(3.6), 0,
      { SP(-1.39678, 0.00286, 112), SP(-1.19394, 0.07836, 96) } },
    { "Burning Ship",    K_SHIP, F_POINT, 44, 16, Q28(-0.45), Q28(-0.45), 0, Q28(3.0), 0,
      { SP(-1.762, -0.028, 80), SP(0.76984, -1.22101, 96) } },
    { "Celtic Set",      K_CELTIC, F_POINT, 44, 16, Q28(-0.6), 0, 0, Q28(3.0), 0,
      { SP(-1.27622, 0.35049, 88), SP(-1.48366, 0.62842, 72) } },
    { "Buffalo",         K_BUFFALO, F_POINT, 44, 16, Q28(-0.6), Q28(-0.35), 0, Q28(3.0), 0,
      { SP(-1.74712, -0.00119, 104), SP(-1.03906, 0.05983, 88) } },
    { "Heart Set",       K_HEART, F_POINT, 44, 16, Q28(-0.4), 0, 0, Q28(3.0), 0,
      { SP(-0.468, 0.76076, 104), SP(0.39029, 1.05069, 104) } },
    { "Split Ship",      K_PERPSHIP, F_POINT, 44, 16, Q28(-0.6), 0, 0, Q28(2.9), 0,
      { SP(-1.39454, 0.00089, 104), SP(0.33056, -0.56772, 104) } },
    { "Barnsley's Gate", K_BARNSLEY1, F_POINT, 44, 12, 0, 0, 0, Q28(3.4), 0,
      { SP(-1.0795, 0.45175, 56), SP(-0.95201, 0.8571, 56) } },
};
#undef J
#undef JK
#undef SP
#define NTYPES   ((int)(sizeof(ftype) / sizeof(ftype[0])))
#define NJULIAS  20             /* the first ones; the rest have F_POINT */
#define SPOTS(t) ((t)->spot[3].deep ? 4 : (t)->spot[2].deep ? 3 : (t)->spot[1].deep ? 2 : 1)

/* ---- where one looks --------------------------------------------------- */

struct FView { LONG x, y, h; ULONG rot; };      /* the middle, the height (both * 2^28), 65536 a turn */

/* h / 2^(lz / 65536) */
static LONG zoomed(LONG h, LONG lz)
{
    ULONG f, p;
    if (lz < 0) lz = 0;
    h >>= lz >> 16;
    f = (ULONG)(lz & 65535) >> 1;                       /* 2^-f, f 0..1, to 3/10000 */
    p = 32768 - (((22683 - (((7609 - ((1311 * f) >> 15)) * f) >> 15)) * f) >> 15);
    return (LONG)(((long long)h * (LONG)p) >> 15);
}

/* dx, dy across a view, turned with it */
static void turned(LONG dx, LONG dy, ULONG rot, LONG *ox, LONG *oy)
{
    LONG c = fcos(rot), s = fsin(rot);
    *ox = (LONG)(((long long)dx * c - (long long)dy * s) >> 15);
    *oy = (LONG)(((long long)dx * s + (long long)dy * c) >> 15);
}

/* what 4 bits before the point can hold (a very wide window's corners) */
static LONG in8(long long v) { return v > 0x7fffffffLL ? 0x7fffffffL : v < -0x7fffffffLL ? -0x7fffffffL : (LONG)v; }

/* fill in a job: a grid gw x gh over the view v (sym: its upper half only) */
static void make_job(struct FJob *j, const struct FType *t, int gw, int gh, const struct FView *v, LONG cx, LONG cy,
                     int turns, int sym)
{
    LONG d = v->h / gh, dx, dy;
    turned(d, 0, v->rot, &dx, &dy);
    j->points = gw - 2;
    j->lines = (sym ? gh / 2 : gh) - 2;
    j->turns = turns - 2;
    j->longs = gw - 1;
    j->kind = t->kernel * 2 + (t->flags & F_POINT ? 1 : 0);
    j->cx = ieee(cx, 28);
    j->cy = ieee(cy, 28);
    j->dxx = ieee(dx, 28);
    j->dxy = ieee(dy, 28);
    j->dyx = ieee(-dy, 28);
    j->dyy = ieee(dx, 28);
    /* the point before the first. (>> 1 and not / 2: m68k-amigaos-gcc 6.5
       loses the lower half of a signed 64-bit number it halves with / 2) */
    j->x = ieee(in8((long long)v->x - (((long long)(gw + 1) * dx - (long long)(gh - 1) * dy) >> 1)), 28);
    j->y = ieee(in8((long long)v->y - (((long long)(gw + 1) * dy + (long long)(gh - 1) * dx) >> 1)), 28);
}

/* ---- what comes back --------------------------------------------------- */

static WORD f_frac[14 * 64];            /* |z|^2 -> how far past the edge it got, steps * 256 */
#define NCURVE (TURNS_MAX * 2 * 16)
static UWORD f_curve[NCURVE + 1];       /* steps * 16 -> value */
static int f_per = 2;                   /* steps a turn */

/* for each type its own */
static void make_tables(const struct FType *t)
{
    static const UWORD deg[14] = { 256, 256, 256, 256, 256, 256, 256, 406, 512, 594, 256, 0, 0, 256 };  /* log2 of the power */
    int i, k = t->kernel, bar = k == K_BARNSLEY1 || k == K_BARNSLEY2;
    LONG top = t->flags & F_POINT ? 24 + 160 * 16 : 24 + t->turns * (k == K_QUAD ? 32 : 16), all;
    f_per = k == K_QUAD ? 2 : 1;
    for (i = 0; i < 14 * 64; i++) {
        LONG l = (4 + (i >> 6)) * 256 + log2q(64 + (i & 63)) - 6 * 256, f;  /* log2 |z|^2, * 256 */
        if (bar) f = (l - 4 * 256) * 2;                 /* it grows by |c| a step, not by its square */
        else f = (log2q(l) - 10 * 256) * 256 / deg[k];  /* log of (that / 4) */
        f_frac[i] = (WORD)(bar && f > 256 ? 256 : f);
    }
    all = log2q(top) - log2q(24);
    for (i = 0; i <= NCURVE; i++) {
        LONG v = (LONG)((log2q(24 + i) - log2q(24)) * 62000L / all);
        f_curve[i] = (UWORD)(v > 64000 ? 64000 : v);
    }
}

/* an answer -> values; sym: the lower half is the upper one turned round */
static void take_grid(UWORD *g, const ULONG *in, int gw, int gh, int turns, int kernel, int sym)
{
    int i, j;
    for (j = 0; j < (sym ? gh / 2 : gh); j++) {
        const ULONG *m = in;
        const WORD *c = (const WORD *)(in + gw);
        UWORD *up = g + j * gw, *dn = g + gw * gh - 1 - j * gw;
        if (kernel == K_NEWTON) {
            /* a third of the colours for each root; in it, how long it took */
            for (i = 0; i < gw; i++) {
                LONG left = *c++, e = (LONG)(*m >> 23 & 255) - 127, l = (LONG)(*m >> 15 & 65535) - 127 * 256, nu;
                int root = e > 30 ? 1 : e < -60 ? 2 : 0;
                m++;
                if (left < 0) { *up++ = INSIDE; continue; }
                l += root == 1 ? -100 * 256 : root == 2 ? 100 * 256 : 0;       /* log2 of the last step's square */
                l = l > -2560 ? 0 : log2q((ULONG)-l) - log2q(2560);
                nu = ((LONG)(turns - 2) - left) * 256 + 256 - (l > 256 ? 256 : l);
                nu = nu < 0 ? 0 : nu * 5;
                *up++ = (UWORD)(root * 21000 + (nu > 20900 ? 20900 : nu));
            }
        } else for (i = 0; i < gw; i++) {
            LONG left = *c++;
            ULONG bits = *m++;
            UWORD v = INSIDE;
            if (left >= 0) {
                LONG k = (LONG)(bits >> 17) - ((127 + 4) << 6), nu;
                if (k < 0) k = 0;
                if (k > 14 * 64 - 1) k = 14 * 64 - 1;
                nu = ((LONG)(turns - 2) - left) * f_per * 256 + 256 - f_frac[k];
                if (nu < 0) nu = 0;
                nu >>= 4;
                v = f_curve[nu > NCURVE ? NCURVE : nu];
            }
            *up++ = v;
            if (sym) *dn-- = v;
        }
        in += gw + gw / 2;
    }
}

/* ---- colours ---- */

#define NTHEMES 12
#define NKEYS   6
static const char *const theme_name[NTHEMES] = { "AmiWave", "Fire", "Ocean", "Rainbow", "Copper", "Moonlight",
    "Neon", "Forest", "Candy", "Lava", "Peacock", "Boing" };
static const UBYTE theme_key[NTHEMES][NKEYS][3] = {     /* round and round */
    { { 0x18, 0x10, 0x50 }, { 0x70, 0x20, 0xa0 }, { 0xf0, 0x40, 0x90 }, { 0xff, 0x9c, 0x1c }, { 0xff, 0xf0, 0xb0 }, { 0x30, 0x90, 0xe0 } },
    { { 0x20, 0x00, 0x00 }, { 0x90, 0x10, 0x00 }, { 0xf0, 0x50, 0x00 }, { 0xff, 0xb0, 0x10 }, { 0xff, 0xff, 0xb0 }, { 0xc0, 0x30, 0x00 } },
    { { 0x00, 0x10, 0x40 }, { 0x00, 0x40, 0x90 }, { 0x00, 0x90, 0xc8 }, { 0x50, 0xe0, 0xe0 }, { 0xf0, 0xff, 0xff }, { 0x10, 0x60, 0xb0 } },
    { { 0xff, 0x20, 0x20 }, { 0xff, 0xc0, 0x00 }, { 0x30, 0xe0, 0x30 }, { 0x00, 0xd0, 0xe0 }, { 0x30, 0x40, 0xff }, { 0xe0, 0x20, 0xe0 } },
    { { 0x30, 0x10, 0x20 }, { 0x90, 0x40, 0x28 }, { 0xe0, 0x90, 0x50 }, { 0xff, 0xe0, 0xb0 }, { 0x60, 0xa0, 0x90 }, { 0x20, 0x40, 0x50 } },
    { { 0x08, 0x08, 0x18 }, { 0x38, 0x40, 0x68 }, { 0x88, 0x98, 0xc0 }, { 0xf0, 0xf4, 0xff }, { 0x98, 0x90, 0xb8 }, { 0x30, 0x28, 0x50 } },
    { { 0x10, 0x00, 0x20 }, { 0xff, 0x00, 0xa0 }, { 0x20, 0x00, 0x60 }, { 0x00, 0xf0, 0xff }, { 0x08, 0x20, 0x50 }, { 0xa0, 0xff, 0x20 } },
    { { 0x08, 0x18, 0x08 }, { 0x20, 0x60, 0x20 }, { 0x80, 0xb0, 0x30 }, { 0xf0, 0xe0, 0x90 }, { 0x90, 0x60, 0x28 }, { 0x30, 0x28, 0x10 } },
    { { 0xff, 0x80, 0xb0 }, { 0xff, 0xf0, 0xf4 }, { 0x80, 0xe0, 0xe8 }, { 0xb0, 0x90, 0xf0 }, { 0xff, 0xe0, 0x90 }, { 0xe0, 0x50, 0x90 } },
    { { 0x08, 0x04, 0x04 }, { 0x40, 0x08, 0x04 }, { 0x18, 0x04, 0x08 }, { 0xf0, 0x40, 0x08 }, { 0xff, 0xe0, 0x40 }, { 0x80, 0x10, 0x04 } },
    { { 0x04, 0x20, 0x38 }, { 0x00, 0x80, 0x78 }, { 0x40, 0xd8, 0x90 }, { 0xf0, 0xd8, 0x50 }, { 0x50, 0x30, 0xa8 }, { 0x18, 0x18, 0x60 } },
    { { 0xf0, 0xf0, 0xf0 }, { 0xe8, 0x18, 0x10 }, { 0xf8, 0xf8, 0xf8 }, { 0xc0, 0x10, 0x10 }, { 0xa8, 0xa8, 0xb0 }, { 0x70, 0x08, 0x10 } } };
/* the theme's colour at k (0..1023, round and round), brightness b (256: full).
   The theme at full brightness is worked out once: only the brightness is
   left to do for each */
static ULONG theme_rgb(int theme, int k, int b)
{
    static ULONG full[1024];
    static int have = -1;
    ULONG c, r, g, bl;
    if (theme != have) {
        int j, i;
        for (j = 0; j < 1024; j++) {
            int u = j * NKEYS, s = u >> 10, f = u & 1023;
            const UBYTE *p = theme_key[theme][s], *q = theme_key[theme][(s + 1) % NKEYS];
            r = 0;
            for (i = 0; i < 3; i++) r = r << 8 | (ULONG)(p[i] + (q[i] - p[i]) * f / 1024);
            full[j] = r;
        }
        have = theme;
    }
    if (b <= 0) return 0;
    c = full[k & 1023];
    r = (c >> 16) * (ULONG)b;
    g = (c >> 8 & 255) * (ULONG)b;
    bl = (c & 255) * (ULONG)b >> 8;
    if (r > 0xffff) r = 0xffff;
    if (g > 0xffff) g = 0xffff;
    if (bl > 255) bl = 255;
    return (r & 0xff00) << 8 | (g & 0xff00) | bl;
}

/* where in the theme and how bright value i of NLUT is. shift moves the
   colours along, pulse (0..256) is the beat: everything a little brighter;
   fade (0..256): from one fractal to the next through the dark */
static void shade(int i, const struct FType *t, int shift, int pulse, int fade, int *k, int *b)
{
    *k = (i * t->dens / 4 + shift) & 1023;
    *b = 208 + pulse / 4;
    if (t->kernel == K_NEWTON) {
        int r = i % 328;                                        /* towards the root: brighter */
        *b = *b * (256 - (r > 160 ? 160 : r)) >> 8;
    } else if (!(t->flags & F_POINT) && i < 256) *b = *b * (80 + i * 176 / 256) >> 8;    /* far out: darker */
    if (i > NLUT - 24) *b = *b * (NLUT - 1 - i) / 24;            /* the inside: dark, */
    if (i == NLUT - 1) *b = pulse / 3;                          /* it glows on the beat */
    *b = *b * fade >> 8;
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

/* a point of a line between two of the grid's: its value * 256, and how far it
   is to the next, / 2 */
struct FPoint { LONG v; WORD d, pad; };
/* a pixel of a line, the same for all of them: which point (in bytes), and how
   far on to the next (0..511) */
struct FPixel { UWORD at, on; };
#define FPIXELS 4096

#define VALUE(c) ((((const struct FPoint *)((const UBYTE *)r + (c)->at))->v + \
                   (LONG)((const struct FPoint *)((const UBYTE *)r + (c)->at))->d * (WORD)(c)->on) >> 14)

#if defined(__mc68000__) && !defined(__AROS__) && !defined(HOST) && !defined(__ELF__)
/* n pixels (even), two at a time, in the order that suits the 68060: some 9
   cycles each, where the compiler's took more than 20 */
#define FSPAN 1
static void span4(const struct FPixel *c, const struct FPoint *r, const ULONG *lut, ULONG *p, LONG n, int twice)
{
    register const struct FPixel *a0 __asm("a0") = c;
    register const struct FPoint *a1 __asm("a1") = r;
    register const ULONG *a2 __asm("a2") = lut;
    register ULONG *a3 __asm("a3") = p;
    register LONG d6 __asm("d6") = n >> 1;
    register LONG d7 __asm("d7") = 14;
#define FSPAN_TWO \
        "1:  movew %0@+,d0\n" \
        "    movew %0@+,d1\n" \
        "    movew %0@+,d2\n" \
        "    movew %0@+,d3\n" \
        "    mulsw %4@(4,d0:w),d1\n" \
        "    addl %4@(0,d0:w),d1\n" \
        "    mulsw %4@(4,d2:w),d3\n" \
        "    addl %4@(0,d2:w),d3\n" \
        "    asrl %3,d1\n" \
        "    asrl %3,d3\n" \
        "    subql #1,%2\n" \
        "    movel %5@(0,d1:l:4),d4\n" \
        "    movel %5@(0,d3:l:4),d5\n"
    if (d6 <= 0) return;
    if (twice)
        __asm volatile (FSPAN_TWO
            "    movel d4,%1@+\n    movel d4,%1@+\n    movel d5,%1@+\n    movel d5,%1@+\n    tstl %2\n    bne 1b\n"
            : "+a"(a0), "+a"(a3), "+d"(d6) : "d"(d7), "a"(a1), "a"(a2) : "d0", "d1", "d2", "d3", "d4", "d5", "cc", "memory");
    else
        __asm volatile (FSPAN_TWO
            "    movel d4,%1@+\n    movel d5,%1@+\n    tstl %2\n    bne 1b\n"
            : "+a"(a0), "+a"(a3), "+d"(d6) : "d"(d7), "a"(a1), "a"(a2) : "d0", "d1", "d2", "d3", "d4", "d5", "cc", "memory");
}
#endif

/* w x h pixels, each s x s of them the same. zoom: 4096 shows the whole grid,
   more: closer; ox, oy: how far from its middle, grid points * 65536. Colours from lut4 to longs, or from lut1 to bytes. mod: pixels
   from line to line of the buffer. */
static void draw_pixels(const struct Frac *f, int t, LONG zoom, LONG ox, LONG oy, int w, int h, int s,
                        const ULONG *lut4, ULONG *pix4, const UBYTE *lut1, UBYTE *pix1, int mod)
{
    static LONG la[GW_MAX], lb[GW_MAX], va[GW_MAX], vd[GW_MAX];
    static struct FPoint r[GW_MAX + 1];
    static struct FPixel px[FPIXELS + 1];
    LONG *a = la, *b = lb;
    int have = -2, x, y, i, gw = f->gw, nw, nh;
    /* 16.16 steps in the grid, and where the first pixel is */
    LONG q;
    ULONG du, dv, u0, v0;
    if (w > FPIXELS) w = FPIXELS;
    nw = (w + s - 1) / s;
    nh = (h + s - 1) / s;
    du = ((ULONG)(gw - 1) << 16) / nw;
    dv = ((ULONG)(f->gh - 1) << 16) / nh;
    if (zoom < 4096) zoom = 4096;
    du = (ULONG)((unsigned long long)du * 4096 / zoom);
    dv = (ULONG)((unsigned long long)dv * 4096 / zoom);
    /* never past the grid's edge */
    q = (LONG)((((ULONG)(gw - 1) << 16) - du * (nw - 1)) / 2);
    u0 = q + (ox < -q ? -q : ox > q ? q : ox);
    q = (LONG)((((ULONG)(f->gh - 1) << 16) - dv * (nh - 1)) / 2);
    v0 = q + (oy < -q ? -q : oy > q ? q : oy);
    for (x = 0; x < nw; x++, u0 += du) {
        px[x].at = (UWORD)((u0 >> 16) * sizeof(struct FPoint));
        px[x].on = (UWORD)((u0 >> 7) & 511);
    }
    for (y = 0; y < nh; y++, v0 += dv) {
        int c = v0 >> 16, fy = (v0 >> 8) & 255, rows = h - y * s < s ? h - y * s : s;
        const struct FPixel *e = px;
        LONG was;
        if (c > f->gh - 2) { c = f->gh - 2; fy = 255; }
        if (c != have) {
            if (c == have + 1) { LONG *q = a; a = b; b = q; }
            else blend_line(a, f, c, t);
            blend_line(b, f, c + 1, t);
            have = c;
            for (i = 0; i < gw; i++) { LONG v = a[i]; va[i] = v << 8; vd[i] = b[i] - v; }
        }
        /* the line between those two */
        r[0].v = was = va[0] + vd[0] * fy;
        for (i = 1; i < gw; i++) {
            LONG v = va[i] + vd[i] * fy;
            LONG by = v - was;
            r[i - 1].d = (WORD)((by + ((by >> 31) & 511)) >> 9);    /* towards 0: never past the next one */
            r[i].v = was = v;
        }
        r[gw - 1].d = 0;
        if (pix4) {
            ULONG *p = pix4;
            x = nw;
#ifdef FSPAN
            if (s <= 2) {
                int n = (s == 2 ? w >> 1 : w) & ~1;
                span4(px, r, lut4, pix4, n, s == 2);
                e += n;
                p += n * s;
                x -= n;
            }
#endif
            if (s == 1) for (; x > 0; x--, e++) *p++ = lut4[VALUE(e)];
            else for (; x > 0; x--, e++) {
                ULONG v = lut4[VALUE(e)];
                int k = (int)(pix4 + w - p);
                if (k > s) k = s;
                for (i = 0; i < k; i++) *p++ = v;
            }
            for (i = 1; i < rows; i++) memcpy(pix4 + i * mod, pix4, w * 4);
            pix4 += s * mod;
        } else {
            UBYTE *p = pix1;
            if (s == 1) for (x = nw; x > 0; x--, e++) *p++ = lut1[VALUE(e)];
            else for (x = nw; x > 0; x--, e++) {
                UBYTE v = lut1[VALUE(e)];
                int k = (int)(pix1 + w - p);
                if (k > s) k = s;
                for (i = 0; i < k; i++) *p++ = v;
            }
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
