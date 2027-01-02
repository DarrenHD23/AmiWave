/*
 * DSP Galaxy - the galaxies to begin with, the view, and the picture's pixels:
 * integers only and nothing of the Amiga in it (dsp/galaxycheck.c runs it on
 * any machine). The gravity is the DSP's (tools/gendspgalaxy.py).
 *
 * Lengths, speeds and masses are in units of a galaxy's radius and its core's
 * mass, with a gravitational constant of 1, * 65536 (Q16); masses * 2^24.
 * Before it: fractal.h (ieee(), fsin(), the beat)
 */
#ifndef AW_GALAXY_H
#define AW_GALAXY_H

#define SMAX   192              /* heavy stars: as gendspgalaxy.py */
#define BMAX   48
#define BLOCK  16
#define NMAX   2048             /* stars */
#define NROOM  64               /* of them kept for those the user throws in */
#define Q16(v) ((LONG)((v) * 65536.0))          /* (constants only) */

/* a job, as at data_input in gendspgalaxy.py */
struct GJob {
    ULONG seq, n, batches, blocks, state, out, src, mass;
    ULONG eps, dt, mat[12], foc, cx, cy, vk;    /* IEEE floats */
};
#define GJOB_LONGS 26

/* what the DSP says of a star: where in the window (1/8 pixels), 8 * pixels
   a unit of length there, its speed */
struct GOut { WORD x, y, near, fast; };

struct Galaxy {
    ULONG *star;                /* 6 IEEE floats each: where, how fast. The heavy ones first */
    LONG mass[SMAX];
    UBYTE cls[NMAX];            /* the colour, 0..3; + 4: a core */
    int n, s;                   /* stars, heavy ones */
    int scene;
    int thrown[16], nthrown;
};

static ULONG g_rnd = 1;
static ULONG g_dice(ULONG n) { g_rnd = g_rnd * 1103515245UL + 12345UL; return (g_rnd >> 8) % n; }
/* -v..v, the middle likelier */
static LONG g_about(LONG v) { return v ? ((LONG)g_dice(4096) + (LONG)g_dice(4096) - 4095) * (v >> 4) / 256 : 0; }

static ULONG g_root(ULONG v)
{
    ULONG r = 0, b = 1UL << 30;
    while (b > v) b >>= 2;
    while (b) {
        if (v >= r + b) { v -= r + b; r = (r >> 1) + b; }
        else r >>= 1;
        b >>= 2;
    }
    return r;
}

static LONG g_mul(LONG a, LONG b) { return (LONG)(((long long)a * b) >> 16); }

static void put_star(struct Galaxy *g, int i, const LONG *p, const LONG *v, int cls)
{
    ULONG *o = g->star + i * 6;
    int k;
    for (k = 0; k < 3; k++) { o[k] = ieee(p[k], 16); o[k + 3] = ieee(v[k], 16); }
    g->cls[i] = (UBYTE)cls;
}

/* mass: * 2^24; heavy ones first */
static void add_star(struct Galaxy *g, const LONG *p, const LONG *v, LONG mass, int cls)
{
    if (g->n >= NMAX - NROOM) return;
    if (mass) {
        if (g->s != g->n || g->s >= SMAX) return;
        g->mass[g->s++] = mass;
    }
    put_star(g, g->n++, p, v, cls);
}

/* ---- a galaxy ---- */

struct Disc {
    LONG p[3], v[3];            /* its middle, and where that goes */
    int tilt, node;             /* how it lies (65536: all round) */
    LONG core, disc;            /* masses, Q16 */
    LONG in, out;               /* from where to where its stars are */
    LONG hot;                   /* how unruly, Q16 of the speed */
    int back;                   /* turns the other way */
};

static void add_core(struct Galaxy *g, const struct Disc *d) { add_star(g, d->p, d->v, d->core << 8, 3 + 4); }

/* how fast to go round at r */
static LONG round_speed(const struct Disc *d, LONG r, LONG eps2)
{
    ULONG r2 = (ULONG)g_mul(r, r), s = r2 + eps2, q = g_root(s << 10), v2;      /* q: Q13 */
    v2 = (((ULONG)d->core * ((r2 << 11) / s)) >> 11 << 13) / q;
    if (d->disc) v2 += (ULONG)g_mul(d->disc, 65536) / ((ULONG)d->out >> 8) << 8;
    return (LONG)g_root(v2 << 11) * 8 * 181 >> 8;      /* (sqrt(2^16 / 2^11) = 8 * 0.7071) */
}

static void add_disc(struct Galaxy *g, const struct Disc *d, int count, LONG eps2, int heavy, int cls)
{
    LONG ct = fcos((ULONG)d->tilt), st = fsin((ULONG)d->tilt), cn = fcos((ULONG)d->node), sn = fsin((ULONG)d->node);
    LONG each = heavy && count ? (d->disc << 8) / count : 0;
    int i, k;
    for (i = 0; i < count; i++) {
        LONG r = d->in + (LONG)(((ULONG)(d->out - d->in) >> 4) * g_dice(4096) >> 8);
        ULONG a = g_dice(65536);
        LONG ca = fcos(a), sa = fsin(a), w = round_speed(d, r, eps2), hot = g_mul(w, d->hot), p[3], v[3], q[3], u[3];
        if (d->back) w = -w;
        q[0] = g_mul(r, ca * 2); q[1] = g_mul(r, sa * 2); q[2] = g_about(r >> 4);
        u[0] = g_mul(w, -sa * 2) + g_about(hot); u[1] = g_mul(w, ca * 2) + g_about(hot); u[2] = g_about(hot >> 1);
        for (k = 0; k < 2; k++) {
            LONG *f = k ? u : q, *t = k ? v : p, y = g_mul(f[1], ct * 2) - g_mul(f[2], st * 2);
            t[2] = g_mul(f[1], st * 2) + g_mul(f[2], ct * 2);
            t[0] = g_mul(f[0], cn * 2) - g_mul(y, sn * 2);
            t[1] = g_mul(f[0], sn * 2) + g_mul(y, cn * 2);
        }
        for (k = 0; k < 3; k++) { p[k] += d->p[k]; v[k] += d->v[k]; }
        add_star(g, p, v, each, cls);
    }
}

/* ---- the scenes ---- */

enum { G_SPIRAL, G_COLLIDE, G_WHEEL, G_GROUP, G_CLUSTER, G_NURSERY, G_RINGS, G_HOLES, NSCENES };
struct Scene {
    const char *name;
    LONG wide;                  /* how much the window's half height shows at first */
    LONG eps2;                  /* softening, squared */
    int tilt;                   /* seen from */
    LONG pace;                  /* Q16 */
};
static const struct Scene scene_of[NSCENES] = {
    { "Spiral Galaxy",      Q16(1.35), Q16(0.01),   7500, Q16(1.0) },
    { "Colliding Galaxies", Q16(2.6),  Q16(0.008),  7000, Q16(1.2) },
    { "Cartwheel",          Q16(2.0),  Q16(0.01),  10500, Q16(1.1) },
    { "Galaxy Group",       Q16(3.2),  Q16(0.01),   8000, Q16(1.3) },
    { "Star Cluster",       Q16(1.3),  Q16(0.004),  8000, Q16(0.9) },
    { "Star Nursery",       Q16(1.3),  Q16(0.006),  6500, Q16(1.0) },
    { "Planet Rings",       Q16(1.3),  Q16(0.0006), 12000, Q16(0.6) },
    { "Two Black Holes",    Q16(1.9),  Q16(0.006),  9500, Q16(1.1) },
};

static void disc_at(struct Disc *d, LONG x, LONG y, LONG z, LONG vx, LONG vy, LONG vz, int tilt, int node, LONG core)
{
    memset(d, 0, sizeof(*d));
    d->p[0] = x; d->p[1] = y; d->p[2] = z;
    d->v[0] = vx; d->v[1] = vy; d->v[2] = vz;
    d->tilt = tilt; d->node = node; d->core = core;
    d->in = Q16(0.12); d->out = Q16(1);
}

/* the whole of it stays in the middle: without the speed of the mass's centre, which is put at 0 */
static void stay_here(struct Galaxy *g)
{
    int i, k;
    for (k = 0; k < 6; k++) {
        long long sum = 0;
        LONG all = 0, off;
        for (i = 0; i < g->s; i++) {
            LONG m = g->mass[i] >> 10;                          /* Q14 */
            sum += (long long)m * unieee(g->star[i * 6 + k], 16);
            all += m;
        }
        if (all <= 0) return;
        off = (LONG)(sum >> 8) / ((all >> 8) + 1);              /* (each is some units at most) */
        if (!off) continue;
        for (i = 0; i < g->n; i++) g->star[i * 6 + k] = ieee(unieee(g->star[i * 6 + k], 16) - off, 16);
    }
}

/* how many: 0 few, 1, 2 many */
static void make_scene(struct Galaxy *g, int k, int many)
{
    static const int part[3] = { 9, 16, 26 };
    int f = part[many], i, j;
    LONG e = scene_of[k].eps2;
    struct Disc d[4];
#define COUNT(n) ((n) * f / 16)
    g->n = g->s = g->nthrown = 0;
    g->scene = k;
    switch (k) {
    case G_SPIRAL:              /* a heavy disc: its own pull makes the arms, the light stars show them */
        disc_at(d, 0, 0, 0, 0, 0, 0, 0, 0, Q16(0.75));
        d->disc = Q16(0.34);
        d->hot = Q16(0.07);
        add_core(g, d);
        add_disc(g, d, many == 2 ? 95 : many ? 63 : 41, e, 1, 1);
        add_disc(g, d, COUNT(330), e, 0, 0);
        add_disc(g, d, COUNT(80), e, 0, 2);
        break;
    case G_COLLIDE:             /* past each other, and round: the tails, and one galaxy in the end */
        disc_at(d, Q16(-1.5), Q16(-0.75), 0, Q16(0.32), Q16(0.02), 0, 2500, 0, Q16(0.7));
        disc_at(d + 1, Q16(1.5), Q16(0.75), 0, Q16(-0.32), Q16(-0.02), 0, 9000, 12000, Q16(0.7));
        d[0].disc = d[1].disc = Q16(0.3);       /* (its weight spread, they lose way and fall together) */
        add_core(g, d);
        add_core(g, d + 1);
        add_disc(g, d, many == 2 ? 23 : many ? 11 : 7, e, 1, 0);
        add_disc(g, d + 1, many == 2 ? 23 : many ? 11 : 7, e, 1, 1);
        add_disc(g, d, COUNT(440), e, 0, 0);
        add_disc(g, d + 1, COUNT(440), e, 0, 1);
        break;
    case G_WHEEL:               /* a small one right through the middle: rings run outwards */
        disc_at(d, 0, 0, Q16(-0.28), 0, 0, Q16(0.13), 0, 0, Q16(1));
        disc_at(d + 1, Q16(0.06), 0, Q16(1.4), 0, 0, Q16(-0.65), 3000, 0, Q16(0.4));
        d[1].in = Q16(0.08); d[1].out = Q16(0.3);
        d->out = Q16(1.2);
        add_core(g, d);
        add_core(g, d + 1);
        add_disc(g, d, COUNT(940), e, 0, 0);
        add_disc(g, d + 1, COUNT(130), e, 0, 2);
        break;
    case G_GROUP:               /* four, falling together */
        for (i = 0; i < 4; i++) {
            ULONG a = (ULONG)i * 16384 + g_dice(6000);
            LONG ca = fcos(a) * 2, sa = fsin(a) * 2;
            disc_at(d + i, g_mul(ca, Q16(2)), g_mul(sa, Q16(2)), g_about(Q16(0.8)), g_mul(-sa, Q16(0.36)), g_mul(ca, Q16(0.36)),
                    0, (int)g_dice(16000), (int)g_dice(65536), Q16(0.6));
            d[i].out = Q16(0.7);
            d[i].back = i & 1;
            add_core(g, d + i);
        }
        for (i = 0; i < 4; i++) add_disc(g, d + i, COUNT(270), e, 0, i % 3);
        break;
    case G_CLUSTER:             /* a ball, every star pulls on every other: it falls in, and swings */
        for (i = 0; i < (many == 2 ? 184 : many ? 144 : 96); i++) {
            LONG p[3], v[3];
            do { for (j = 0; j < 3; j++) p[j] = (LONG)g_dice(131072) - 65536; }
            while (g_mul(p[0], p[0]) + g_mul(p[1], p[1]) + g_mul(p[2], p[2]) > Q16(1));
            v[0] = g_mul(-p[1], Q16(0.45)) + g_about(Q16(0.15));
            v[1] = g_mul(p[0], Q16(0.45)) + g_about(Q16(0.15));
            v[2] = g_about(Q16(0.15));
            add_star(g, p, v, Q16(1) * 256 / (many == 2 ? 184 : many ? 144 : 96), (int)g_dice(3));
        }
        break;
    case G_NURSERY:             /* a cold disc of heavy stars: it breaks up into knots */
        disc_at(d, 0, 0, 0, 0, 0, 0, 0, 0, Q16(0.2));
        d->disc = Q16(0.8);
        d->hot = Q16(0.05);
        d->in = Q16(0.1);
        add_core(g, d);
        add_disc(g, d, many == 2 ? 180 : many ? 143 : 95, e, 1, 2);
        for (i = 1; i < g->n; i++) g->cls[i] = (UBYTE)(i % 3);
        break;
    case G_RINGS: {             /* a planet's rings, and moons that herd them */
        static const LONG at[4] = { Q16(0.36), Q16(0.62), Q16(0.97), Q16(1.24) };
        static const LONG mm[4] = { Q16(0.0012), Q16(0.003), Q16(0.0022), Q16(0.007) };
        disc_at(d, 0, 0, 0, 0, 0, 0, 0, 0, Q16(1));
        add_core(g, d);
        for (i = 0; i < 4; i++) {
            ULONG a = g_dice(65536);
            LONG w = round_speed(d, at[i], e), p[3], v[3];
            p[0] = g_mul(at[i], fcos(a) * 2); p[1] = g_mul(at[i], fsin(a) * 2); p[2] = 0;
            v[0] = g_mul(w, -fsin(a) * 2); v[1] = g_mul(w, fcos(a) * 2); v[2] = 0;
            add_star(g, p, v, mm[i] * 256, 3);
        }
        for (i = 0; i < 3; i++) {
            d->in = at[i] + Q16(0.035);
            d->out = at[i + 1] - Q16(0.035);
            add_disc(g, d, COUNT(390), e, 0, i == 1 ? 0 : i == 0 ? 1 : 2);
        }
        /* (flat) */
        for (i = g->s; i < g->n; i++) g->star[i * 6 + 2] = g->star[i * 6 + 5] = 0;
        break; }
    case G_HOLES:               /* a pair, and the stars round both */
        disc_at(d, Q16(0.3), 0, 0, 0, Q16(0.62), 0, 0, 0, Q16(0.5));
        disc_at(d + 1, Q16(-0.3), 0, 0, 0, Q16(-0.62), 0, 0, 0, Q16(0.5));
        disc_at(d + 2, 0, 0, 0, 0, 0, 0, 0, 0, Q16(1));
        add_core(g, d);
        add_core(g, d + 1);
        d[0].in = d[1].in = Q16(0.04); d[0].out = d[1].out = Q16(0.11);
        d[2].in = Q16(0.62); d[2].out = Q16(1.6);
        d[2].hot = Q16(0.03);
        add_disc(g, d, COUNT(150), e, 0, 1);
        add_disc(g, d + 1, COUNT(150), e, 0, 2);
        add_disc(g, d + 2, COUNT(780), e, 0, 0);
        break;
    }
    memset(g->star + g->n * 6, 0, (NMAX - g->n) * 24);
    stay_here(g);
}

/* one more, by the user's hand */
static void throw_star(struct Galaxy *g, const LONG *p, const LONG *v, LONG mass)
{
    int i;
    if (g->nthrown >= 16 || g->s >= SMAX || g->n >= NMAX) {     /* instead of the first one thrown */
        if (!g->nthrown) return;
        i = g->thrown[0];
        memmove(g->thrown, g->thrown + 1, sizeof(g->thrown) - sizeof(g->thrown[0]));
        g->nthrown--;
    } else {
        i = g->s++;
        if (i < g->n) {                         /* a light one makes room */
            memcpy(g->star + g->n * 6, g->star + i * 6, 24);
            g->cls[g->n] = g->cls[i];
        }
        g->n++;
    }
    put_star(g, i, p, v, 3 + 4);
    g->mass[i] = mass;
    g->thrown[g->nthrown++] = i;
}

/* ---- the view and the job ---- */

struct GView { ULONG yaw, tilt; LONG wide; };   /* turned by, seen from (65536 a turn); what the half height shows, Q16 */
#define G_FAR 4                                 /* how far away: so many half heights */

static void view_turn(const struct GView *v, LONG m[3][3])      /* Q15 */
{
    LONG c = fcos(v->yaw), s = fsin(v->yaw), ct = fcos(v->tilt), st = fsin(v->tilt);
    m[0][0] = c; m[0][1] = -s; m[0][2] = 0;
    m[1][0] = s * ct >> 15; m[1][1] = c * ct >> 15; m[1][2] = -st;
    m[2][0] = s * st >> 15; m[2][1] = c * st >> 15; m[2][2] = ct;
}

/* mass: where the masses for the DSP go. dt: Q16; zoom: 4096, more: closer.
   The addresses are the caller's. */
static void make_gjob(struct GJob *j, const struct Galaxy *g, const struct GView *v, LONG dt, LONG zoom,
                      int pw, int ph, int asp_x, int asp_y, ULONG *mass)
{
    LONG m[3][3], far = v->wide * G_FAR;
    int i, k, nb = (g->s + BMAX - 1) / BMAX, n;
    if (nb < 1) nb = 1;
    n = (g->s + nb - 1) / nb;
    n = (n + 1) & ~1;
    if (n < 2) n = 2;
    j->n = n;
    j->batches = (ULONG)(nb - 2);
    j->blocks = (ULONG)((g->n + BLOCK - 1) / BLOCK - 2);
    /* (3/2: the DSP's sum gives 2/3 of it) */
    for (i = 0; i < n * nb; i++)
        mass[i] = i < g->s ? ieee((LONG)(((unsigned long long)g->mass[i] * (ULONG)(dt + (dt >> 1))) >> 12), 28) : 0;
    j->eps = ieee(scene_of[g->scene].eps2, 16);
    j->dt = ieee(dt, 16);
    view_turn(v, m);
    for (i = 0; i < 3; i++) {
        for (k = 0; k < 3; k++) j->mat[i * 4 + k] = ieee(i ? m[i][k] : m[i][k] * asp_y / asp_x, 15);
        j->mat[i * 4 + 3] = i == 2 ? ieee(far, 16) : 0;
    }
    /* 8ths of a pixel: half the height is `wide` at the middle's depth; the window's shape: the narrower way */
    {
        LONG half = (LONG)pw * asp_x < (LONG)ph * asp_y ? (LONG)pw * asp_x / asp_y : ph;
        j->foc = ieee((LONG)((unsigned long long)((ULONG)half * 4 * G_FAR) * (ULONG)zoom >> 4), 8);
    }
    j->cx = ieee(pw * 4, 0);
    j->cy = ieee(ph * 4, 0);
    j->vk = ieee(64, 0);
}

/* how far a pixel is at the middle's depth, Q16 */
static LONG a_pixel(const struct GView *v, int pw, int ph, int asp_x, int asp_y)
{
    LONG half = (LONG)pw * asp_x < (LONG)ph * asp_y ? (LONG)pw * asp_x / asp_y : ph;
    return v->wide * 2 / (half > 0 ? half : 1);
}

/* x, y in the window's plane (Q16) to where that is */
static void from_view(const struct GView *v, LONG x, LONG y, LONG *p)
{
    LONG m[3][3];
    int k;
    view_turn(v, m);
    for (k = 0; k < 3; k++) p[k] = (LONG)(((long long)x * m[0][k] + (long long)y * m[1][k]) >> 15);
}

/* ---- the picture: a byte a pixel, the colour * 64 + how bright ---- */

static void glow(UBYTE *p, int cls, int v)
{
    int i = *p & 63;
    if (v >= i) *p = (UBYTE)(cls << 6 | (i + v > 63 ? 63 : i + v));
    else *p = (UBYTE)((*p & 0xc0) | (i + v > 63 ? 63 : i + v));
}

#define BALL_MAX 24
static void glow_ball(UBYTE *b, int w, int h, int mod, int x, int y, int r, int cls)
{
    /* how bright, by the square of how far from the middle: a divide each, so
       worked out once for a radius (each has a place of its own in here) */
    static UBYTE lit[BALL_MAX * (BALL_MAX + 1) * (2 * BALL_MAX + 1) / 6 + BALL_MAX + 1], known[BALL_MAX + 1];
    int i, j, rr = r * r;
    UBYTE *l;
    if (r < 1 || r > BALL_MAX) return;
    l = lit + (r - 1) * r * (2 * r - 1) / 6 + r;
    if (!known[r]) {
        for (i = 0; i <= rr; i++) l[i] = (UBYTE)(64 * (rr - i) / (rr + 7 * i));
        known[r] = 1;
    }
    for (j = -r; j <= r; j++) {
        if (y + j < 0 || y + j >= h) continue;
        for (i = -r; i <= r; i++) {
            int d = i * i + j * j;
            if (d > rr || x + i < 0 || x + i >= w) continue;
            d = l[d];
            if (d > 1) glow(b + (y + j) * mod + x + i, cls, d);
        }
    }
}

/* by: 1: the colours say how fast they are. middle: GOut.near at the middle's depth */
static void draw_stars(UBYTE *b, int w, int h, int mod, const struct GOut *o, const struct Galaxy *g, int by, LONG middle, int pulse)
{
    int i, heavy = g->s;
    LONG q = middle > 0 ? (22L << 12) / middle : 0;
    for (i = 0; i < g->n; i++, o++) {
        int x = o->x - 4, y = o->y - 4, fx, fy, v, cls = g->cls[i];
        LONG l;
        UBYTE *p;
        if (o->near <= 0 || o->near > middle * 5) continue;     /* behind us, or right in front */
        if (cls & 4) {
            int r = (int)(o->near / 90) + 3 + (pulse >> 7);
            if (r > 24) r = 24;
            if (o->x > -256 && o->y > -256 && (o->x >> 3) < w + 32 && (o->y >> 3) < h + 32)
                glow_ball(b, w, h, mod, o->x >> 3, o->y >> 3, r, by ? 3 : cls & 3);
            continue;
        }
        if (x < 0 || y < 0) continue;
        fx = x & 7; fy = y & 7;
        x >>= 3; y >>= 3;
        if (x >= w - 1 || y >= h - 1) continue;
        l = (o->near * q) >> 12;
        if (i < heavy) l += l >> 1;
        l += o->fast > 160 ? 10 : o->fast >> 4;
        if (l > 63) l = 63;
        if (l < 5) l = 5;
        if (by) cls = o->fast > 110 ? 0 : o->fast > 45 ? 1 : 2;
        cls &= 3;
        if (i < heavy && g->n < 400) {          /* a few heavy ones only: larger */
            if (x > 1 && y > 1 && x < w - 2 && y < h - 2) glow_ball(b, w, h, mod, o->x >> 3, o->y >> 3, l > 40 ? 3 : 2, cls);
            continue;
        }
        v = (int)l + (int)(l >> 2);
        p = b + y * mod + x;
        glow(p, cls, v * (8 - fx) * (8 - fy) >> 6);
        glow(p + 1, cls, v * fx * (8 - fy) >> 6);
        glow(p + mod, cls, v * (8 - fx) * fy >> 6);
        glow(p + mod + 1, cls, v * fx * fy >> 6);
    }
}

/* how each byte fades to the next picture: trails 0 none, 1 short, 2 long.
   Never to nothing at once: 1 is drawn, in black, then it is 0 */
static void make_fade(UBYTE *f, int trails)
{
    int i;
    for (i = 0; i < 256; i++) {
        int v = i & 63, n = trails == 2 ? v - (v + 9) / 10 : trails ? v - (v + 2) / 3 : 1;
        if (n < 1) n = 1;
        f[i] = (UBYTE)(v <= 1 ? 0 : (i & 0xc0) | n);
    }
}

/* to pixels, and faded for the next time; what was and stays black is skipped.
   w: a multiple of 4 is best; mod4: longs a line */
static void show_stars(UBYTE *b, int w, int h, int mod, const UBYTE *fade, const ULONG *lut4, ULONG *pix4, int mod4,
                       const UBYTE *lut1, UBYTE *pix1)
{
    int y, n, longs = (w + 3) >> 2;
    for (y = 0; y < h; y++) {
        ULONG *s = (ULONG *)(b + y * mod);
        if (pix4) {
            ULONG *d = pix4 + y * mod4;
            for (n = longs; n > 0; n--, s++, d += 4) if (*s) {
                UBYTE *q = (UBYTE *)s;
                d[0] = lut4[q[0]]; d[1] = lut4[q[1]]; d[2] = lut4[q[2]]; d[3] = lut4[q[3]];
                q[0] = fade[q[0]]; q[1] = fade[q[1]]; q[2] = fade[q[2]]; q[3] = fade[q[3]];
            }
        } else {
            UBYTE *d = pix1 + y * mod4;
            for (n = longs; n > 0; n--, s++, d += 4) if (*s) {
                UBYTE *q = (UBYTE *)s;
                d[0] = lut1[q[0]]; d[1] = lut1[q[1]]; d[2] = lut1[q[2]]; d[3] = lut1[q[3]];
                q[0] = fade[q[0]]; q[1] = fade[q[1]]; q[2] = fade[q[2]]; q[3] = fade[q[3]];
            }
        }
    }
}

/* ---- the colours ---- */

#define NGTHEMES 7
#define BY_SPEED 1
static const char *const gtheme_name[NGTHEMES] = { "Natural", "By speed", "Fire and ice", "Emerald", "Sunset", "Neon", "Starlight" };
static const UBYTE gtheme[NGTHEMES][4][3] = {
    { { 120, 170, 255 }, { 255, 196, 110 }, { 255, 130, 165 }, { 255, 240, 215 } },
    { {  90, 190, 255 }, { 255, 205,  80 }, { 235,  70,  50 }, { 255, 245, 230 } },
    { {  80, 200, 255 }, { 255, 110,  40 }, { 190, 220, 255 }, { 255, 255, 255 } },
    { {  70, 240, 150 }, { 190, 255, 110 }, {  60, 200, 220 }, { 235, 255, 225 } },
    { { 255, 120,  80 }, { 255, 200,  90 }, { 200,  90, 190 }, { 255, 235, 200 } },
    { {  60, 255, 240 }, { 255,  70, 220 }, { 150, 110, 255 }, { 255, 255, 255 } },
    { { 205, 215, 235 }, { 235, 225, 205 }, { 190, 200, 225 }, { 255, 255, 255 } },
};

/* byte i's colour; pulse 0..256: the beat; fade 0..256: through the dark to the next scene */
static ULONG gcolour(int theme, int i, int pulse, int fade)
{
    const UBYTE *c = gtheme[theme][i >> 6];
    int v = i & 63, k, b, white;
    ULONG r = 0;
    if (v <= 1) return 0;
    b = 24 + v * 6;                             /* up to the full colour at 38, white from there */
    if (v < 5) b = v * 10;
    b = (b + (b * pulse >> 10)) * fade >> 8;
    white = b > 256 ? b - 256 : 0;
    if (b > 256) b = 256;
    if (white > 200) white = 200;
    for (k = 0; k < 3; k++) {
        int q = c[k] * b >> 8;
        q += (255 - q) * white >> 8;
        r = r << 8 | (ULONG)q;
    }
    return r;
}

#endif
