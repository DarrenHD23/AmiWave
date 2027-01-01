/*
 * The Fractals' formulas in C, for the 68k (with an FPU, and without) and the
 * ZZ9000's ARM: the same job and the same answer as the DSP's program
 * (gendspjulia.py). Included with
 *   FC_NAME   the function to make: one line of a job
 *   FC_FLOAT  floats; without it, integers with 12 bits after the point and
 *             16 x 16 bit multiplies' reach (good for some 16 times closer)
 */
#ifdef FC_FLOAT
#define R          float
#define MUL(a, b)  ((a) * (b))
#define RECIP(m)   (1.0f / ((m) < 1e-12f ? 1e-12f : (m)))
#define KR(v)      ((R)(v))
#else
#define R          LONG
#define MUL(a, b)  (((a) * (b)) >> 12)          /* right up to |a * b| = 127 */
#define RECIP(m)   ((1L << 24) / ((m) < 205 ? 205 : (m)))
#define KR(v)      ((R)((v) * 4096.0))
#endif

static void FC_NAME(const struct FJob *j, int line, ULONG *out)
{
    int w = (int)j->points + 2, turns = (int)j->turns + 2, kernel = (int)(j->kind >> 1), point = (int)(j->kind & 1), i, n;
    WORD *count = (WORD *)(out + w);
    R bail = KR(16), cx, cy;
#ifdef FC_FLOAT
    union { ULONG u; float f; } b;
    float px, py, dx, dy;
#define GET(v) (b.u = (v), b.f)
    px = GET(j->x); px += GET(j->dyx) * (float)line;
    py = GET(j->y); py += GET(j->dyy) * (float)line;
    dx = GET(j->dxx); dy = GET(j->dxy);
    cx = GET(j->cx); cy = GET(j->cy);
#else
    LONG px = unieee(j->x, 28) + unieee(j->dyx, 28) * line, py = unieee(j->y, 28) + unieee(j->dyy, 28) * line;
    LONG dx = unieee(j->dxx, 28), dy = unieee(j->dxy, 28);
    cx = unieee(j->cx, 12); cy = unieee(j->cy, 12);
    if (kernel == K_QUARTIC || kernel == K_QUINTIC) bail = KR(4);       /* or the powers don't fit */
#endif
    for (i = 0; i < w; i++) {
#ifndef FC_FLOAT
        int twice = 0;
#endif
        R x, y, x2, y2, t, u, v, m = 0, zx = 0, zy = 0;
        px += dx; py += dy;
#ifdef FC_FLOAT
        x = px; y = py;
#define TOO_FAR
#define HALFWAY
#else
        x = px >> 16; y = py >> 16;
        /* before the squares overflow */
#define TOO_FAR if ((ULONG)(x + (8L << 12)) > (16UL << 12) || (ULONG)(y + (8L << 12)) > (16UL << 12)) { \
            t = x < 0 ? -x : x; u = y < 0 ? -y : y; \
            if (t > (250L << 12)) t = 250L << 12; \
            if (u > (250L << 12)) u = 250L << 12; \
            m = (((t >> 5) * (t >> 5)) >> 2) + (((u >> 5) * (u >> 5)) >> 2); break; }
        /* the same in the middle of a turn: |z|^2 after one more step is about
           its square, so twice its logarithm */
#define HALFWAY do { TOO_FAR } while (0); if (m >= KR(64)) { twice = 1; break; }
#endif
        if (point) { cx = x; cy = y; }
#define LOOP(BODY) for (n = 0; n < turns; n++) { TOO_FAR x2 = MUL(x, x); y2 = MUL(y, y); m = x2 + y2; if (m >= bail) break; BODY } break;
#define STEP(X, Y) t = X; y = Y; x = t;
#define ABS(a) ((a) < 0 ? -(a) : (a))
        switch (kernel) {
        case K_QUAD:     LOOP(STEP(x2 - y2 + cx, 2 * MUL(x, y) + cy) { HALFWAY }
                              x2 = MUL(x, x); y2 = MUL(y, y); STEP(x2 - y2 + cx, 2 * MUL(x, y) + cy))
        case K_TRICORN:  LOOP(STEP(x2 - y2 + cx, cy - 2 * MUL(x, y)))
        case K_SHIP:     LOOP(u = 2 * MUL(x, y); STEP(x2 - y2 + cx, ABS(u) + cy))
        case K_CELTIC:   LOOP(u = x2 - y2; STEP(ABS(u) + cx, 2 * MUL(x, y) + cy))
        case K_BUFFALO:  LOOP(u = x2 - y2; v = 2 * MUL(x, y); STEP(ABS(u) + cx, ABS(v) + cy))
        case K_HEART:    LOOP(u = ABS(x); STEP(x2 - y2 + cx, cy - 2 * MUL(u, y)))
        case K_PERPSHIP: LOOP(u = ABS(y); STEP(x2 - y2 + cx, cy - 2 * MUL(x, u)))
        case K_CUBIC:    LOOP(u = x2 - 3 * y2; v = 3 * x2 - y2; STEP(MUL(x, u) + cx, MUL(y, v) + cy))
        case K_QUARTIC:  LOOP(u = x2 - y2; v = 2 * MUL(x, y); STEP(MUL(u, u) - MUL(v, v) + cx, 2 * MUL(u, v) + cy))
        case K_QUINTIC:  LOOP(u = x2 - y2; v = 2 * MUL(x, y); x2 = MUL(u, u) - MUL(v, v); y2 = 2 * MUL(u, v);
                              STEP(MUL(x2, x) - MUL(y2, y) + cx, MUL(x2, y) + MUL(y2, x) + cy))
        case K_PHOENIX:  LOOP(u = x; v = y; STEP(x2 - y2 + cx + MUL(cy, zx), 2 * MUL(x, y) + MUL(cy, zy)) zx = u; zy = v;)
        case K_BARNSLEY1: LOOP(u = x >= 0 ? x - KR(1) : x + KR(1); STEP(MUL(u, cx) - MUL(y, cy), MUL(u, cy) + MUL(y, cx)))
        case K_BARNSLEY2: LOOP(u = MUL(x, cy) + MUL(y, cx) >= 0 ? x - KR(1) : x + KR(1);
                              STEP(MUL(u, cx) - MUL(y, cy), MUL(u, cy) + MUL(y, cx)))
        default:
            for (n = 0; n < turns; n++) {
                TOO_FAR
                t = RECIP(MUL(x, x) + MUL(y, y));
                u = MUL(x, t); v = -MUL(y, t);
                t = MUL(u, u) - MUL(v, v); v = 2 * MUL(u, v);           /* 1 / z^2 */
                t = MUL(t - x, KR(0.3333333)) + cx; v = MUL(v - y, KR(0.3333333)) + cy;
                x += t; y += v;
                m = MUL(t, t) + MUL(v, v);
                if (m < KR(0.001)) break;
            }
            break;
        }
        count[i] = (WORD)(n < turns ? turns - 2 - n : -5);
        {
            ULONG e;
#ifdef FC_FLOAT
            b.f = m; e = b.u;
#else
            e = ieee(m, 12);
            if (twice) e = e * 2 - (127UL << 23);
#endif
            if (kernel == K_NEWTON) {           /* which root, in the exponent */
                if (e < 0x25800000UL) e = 0x25800000UL;                 /* 2^-52 */
                if (y > KR(0.4)) e += 100UL << 23;
                else if (y < KR(-0.4)) e = e > (102UL << 23) ? e - (100UL << 23) : 1UL << 23;
            }
            out[i] = e;
        }
    }
}
#undef R
#undef MUL
#undef RECIP
#undef KR
#undef GET
#undef TOO_FAR
#undef HALFWAY
#undef LOOP
#undef STEP
#undef ABS
#undef FC_NAME
#undef FC_FLOAT
