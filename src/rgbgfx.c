/*
 * AmiWave - small antialiased 32-bit drawing library (portable C)
 */
#include <stdlib.h>
#include <string.h>
#include "rgbgfx.h"
#include "inflate.h"

/* ---- pixels ------------------------------------------------------- */

/* the clip (the whole buffer when none is set) */
#define XL(b) ((b)->cx1 ? (b)->cx0 : 0)
#define YT(b) ((b)->cx1 ? (b)->cy0 : 0)
#define XR(b) ((b)->cx1 ? (b)->cx1 - 1 : (b)->w - 1)
#define YB(b) ((b)->cx1 ? (b)->cy1 - 1 : (b)->h - 1)

/* d blended towards the colour (whose parts times a1 are crb, cag: see
   BLENDC) by a1/256: red and blue, then alpha and green, two at a time in
   one 32-bit multiply each (no lane can carry into the next) */
#define BLENDC(c, a1, crb, cag) \
    ((crb) = ((c) & 0xff00ffUL) * (a1), (cag) = ((((c) >> 8) & 255) | 0xff0000UL) * (a1))
static inline uint32_t blend1(uint32_t d, unsigned ia, uint32_t crb, uint32_t cag)
{
    return ((((d & 0xff00ffUL) * ia + crb) >> 8) & 0xff00ffUL)
         | ((((d >> 8) & 0xff00ffUL) * ia + cag) & 0xff00ff00UL);
}

static inline void plot(struct RBuf *b, int x, int y, rgb_t c, int a)
{
    uint32_t *p, crb, cag;
    unsigned a1;
    if (a <= 0 || x < XL(b) || x > XR(b) || y < YT(b) || y > YB(b)) return;
    if (a > 255) a = 255;
    p = b->px + y * b->w + x;
    a1 = a + (a >> 7);              /* 0..256 */
    BLENDC(c, a1, crb, cag);
    *p = blend1(*p, 256 - a1, crb, cag);
}

void rg_clear(struct RBuf *b, uint32_t argb)
{
    int i, n = b->w * b->h;
    for (i = 0; i < n; i++) b->px[i] = argb;
}

void rg_rect(struct RBuf *b, int x0, int y0, int x1, int y1, rgb_t c, int a)
{
    int x, y;
    if (x0 < XL(b)) x0 = XL(b);
    if (y0 < YT(b)) y0 = YT(b);
    if (x1 > XR(b)) x1 = XR(b);
    if (y1 > YB(b)) y1 = YB(b);
    if (a >= 255) {
        uint32_t v = 0xff000000UL | c;
        for (y = y0; y <= y1; y++) {
            uint32_t *p = b->px + y * b->w + x0;
            for (x = x0; x <= x1; x++) *p++ = v;
        }
        return;
    }
    for (y = y0; y <= y1; y++)
        for (x = x0; x <= x1; x++) plot(b, x, y, c, a);
}

static unsigned long isqrt(unsigned long v)
{
    unsigned long r = 0, bit = 1UL << 30;
    /* skip most of the top bits in two steps instead of one at a time */
    if (v < (1UL << 16)) bit = 1UL << 14;
    if (v < (1UL << 8)) bit = 1UL << 6;
    while (bit > v) bit >>= 2;
    while (bit) {
        if (v >= r + bit) { v -= r + bit; r = (r >> 1) + bit; }
        else r >>= 1;
        bit >>= 2;
    }
    return r;
}

/* v / 255 for v in 0..65534, without a divide (slow on the 68060) */
#define DIV255(v) ((((unsigned)(v)) + (((unsigned)(v)) >> 8) + 1) >> 8)

/* coverage from a signed distance in FX units (negative = inside) */
static inline int cov(long d)
{
    long c = (FX / 2 - d) * 255 / FX;
    return c < 0 ? 0 : c > 255 ? 255 : (int)c;
}

/* ---- shapes -------------------------------------------------------- */

/* fills x0..x1 of row y at full coverage: the fast path for shape interiors */
static void span(struct RBuf *b, int y, int x0, int x1, rgb_t c, int a)
{
    uint32_t *p;
    unsigned a1, ia, cr, cg, cb;
    if (y < YT(b) || y > YB(b) || a <= 0) return;
    if (x0 < XL(b)) x0 = XL(b);
    if (x1 > XR(b)) x1 = XR(b);
    if (x1 < x0) return;
    p = b->px + y * b->w;
    if (a >= 255) {
        uint32_t v = 0xff000000UL | c;
        for (; x0 <= x1; x0++) p[x0] = v;
        return;
    }
    a1 = a + (a >> 7);
    ia = 256 - a1;
    {
        uint32_t crb, cag, *q = p + x0, *e = p + x1 + 1;
        BLENDC(c, a1, crb, cag);
        (void)cr; (void)cg; (void)cb;
        while (q < e) { *q = blend1(*q, ia, crb, cag); q++; }
    }
}

void rg_disc(struct RBuf *b, int cx, int cy, int r, rgb_t c, int a)
{
    int y0 = (cy - r) / FX - 1, y1 = (cy + r) / FX + 1;
    long rin = r > FX ? r - FX : 0, rout = r + FX;
    long rin2 = rin * rin, rout2 = rout * rout;
    long po2 = (long)(r + FX / 2) * (r + FX / 2), pi2 = r > FX / 2 ? (long)(r - FX / 2) * (r - FX / 2) : -1;
    int x, y;
    if (y0 < YT(b)) y0 = YT(b);
    if (y1 > YB(b)) y1 = YB(b);
    for (y = y0; y <= y1; y++) {
        long dy = y * FX + FX / 2 - cy, dy2 = dy * dy, ho, hi;
        int xa, xb, ia = 1, ib = 0;
        if (dy2 >= rout2) continue;
        ho = (long)isqrt(rout2 - dy2);
        xa = (cx - ho) / FX - 1; xb = (cx + ho) / FX + 1;
        if (xa < XL(b)) xa = XL(b);
        if (xb > XR(b)) xb = XR(b);
        if (dy2 < rin2) {
            /* pixels whose centres are within rin: fully covered */
            hi = (long)isqrt(rin2 - dy2);
            ia = (int)((cx - hi - FX / 2 + FX - 1) / FX);
            ib = (int)((cx + hi - FX / 2) / FX);
            if (ia < xa) ia = xa;
            if (ib > xb) ib = xb;
            span(b, y, ia, ib, c, a);
        }
        for (x = xa; x <= xb; x++) {
            long dx, d2;
            if (x >= ia && x <= ib) { x = ib; continue; }
            dx = x * FX + FX / 2 - cx; d2 = dx * dx + dy2;
            if (d2 >= po2) continue;                    /* coverage 0 */
            if (d2 <= pi2) plot(b, x, y, c, a);
            else plot(b, x, y, c, DIV255(a * cov((long)isqrt(d2) - r)));
        }
    }
}

void rg_ring(struct RBuf *b, int cx, int cy, int r, int thick, rgb_t c, int a)
{
    int x0 = (cx - r - thick) / FX - 1, x1 = (cx + r + thick) / FX + 1;
    int y0 = (cy - r - thick) / FX - 1, y1 = (cy + r + thick) / FX + 1;
    long half = thick / 2;
    long ro = r + half + FX, ri = r - half - FX;
    long ro2 = ro * ro, ri2 = ri > 0 ? ri * ri : 0;
    int x, y;
    if (y0 < YT(b)) y0 = YT(b);
    if (x0 < XL(b)) x0 = XL(b);
    if (y1 > YB(b)) y1 = YB(b);
    if (x1 > XR(b)) x1 = XR(b);
    for (y = y0; y <= y1; y++) {
        long dy = y * FX + FX / 2 - cy;
        for (x = x0; x <= x1; x++) {
            long dx = x * FX + FX / 2 - cx, d2 = dx * dx + dy * dy, d;
            if (d2 >= ro2 || d2 <= ri2) continue;
            d = (long)isqrt(d2) - r;
            if (d < 0) d = -d;
            plot(b, x, y, c, DIV255(a * cov(d - half)));
        }
    }
}

void rg_capsule(struct RBuf *b, int ax, int ay, int bx, int by, int rad, rgb_t c, int a)
{
    int x0 = (ax < bx ? ax : bx) - rad, x1 = (ax > bx ? ax : bx) + rad;
    int y0 = (ay < by ? ay : by) - rad, y1 = (ay > by ? ay : by) + rad;
    long vx = bx - ax, vy = by - ay, len2 = vx * vx + vy * vy, len;
    long ro = rad + FX / 2, ri = rad - FX / 2;          /* coverage 0 beyond ro, full within ri */
    long ro2 = ro * ro, ri2 = ri > 0 ? ri * ri : -1, cout, cin;
    int x, y;
    x0 = x0 / FX - 1; x1 = x1 / FX + 1; y0 = y0 / FX - 1; y1 = y1 / FX + 1;
    if (y0 < YT(b)) y0 = YT(b);
    if (x0 < XL(b)) x0 = XL(b);
    if (y1 > YB(b)) y1 = YB(b);
    if (x1 > XR(b)) x1 = XR(b);
    if (x1 < x0) return;
    len = (long)isqrt((unsigned long)len2);
    /* beside the segment the distance is |cross| / len: compare cross with
       these instead of dividing, except in the anti-aliased edge */
    cout = ro * len; cin = ri > 0 ? ri * len : -1;
    for (y = y0; y <= y1; y++) {
        long px = x0 * FX + FX / 2 - ax, py = y * FX + FX / 2 - ay;
        long dot = px * vx + py * vy, cross = px * vy - py * vx;
        long ddot = FX * vx, dcross = FX * vy;
        int xa = x0, xb = x1;
        /* every covered pixel has |cross| < cout (the caps too): on this row
           that is a run of x, found with two divides instead of testing all */
        if (len) {
            if (dcross) {
                long j0 = (-cout - cross) / dcross, j1 = (cout - cross) / dcross;
                if (j0 > j1) { long t = j0; j0 = j1; j1 = t; }
                if (j0 - 1 > 0) xa = x0 + (int)(j0 - 1 < x1 - x0 ? j0 - 1 : x1 - x0 + 1);
                if (j1 + 1 < x1 - x0) xb = x0 + (int)(j1 + 1 > -1 ? j1 + 1 : -1);
            } else if ((cross < 0 ? -cross : cross) >= cout) continue;
            if (xa > x0) {
                long k = xa - x0;
                px += k * FX; dot += k * ddot; cross += k * dcross;
            }
        }
        for (x = xa; x <= xb; x++, px += FX, dot += ddot, cross += dcross) {
            long d;
            if (dot > 0 && dot < len2) {
                long ac = cross < 0 ? -cross : cross;
                if (ac >= cout) continue;
                if (ac <= cin) { plot(b, x, y, c, a); continue; }
                d = ac / len - rad;
            } else {
                long qx = px, qy = py, d2;
                if (dot >= len2 && len2) { qx -= vx; qy -= vy; }
                d2 = qx * qx + qy * qy;
                if (d2 >= ro2) continue;
                if (d2 <= ri2) { plot(b, x, y, c, a); continue; }
                d = (long)isqrt((unsigned long)d2) - rad;
            }
            plot(b, x, y, c, DIV255(a * cov(d)));
        }
    }
}

/* overlap of pixel p ([p*FX, p*FX+FX)) with [lo, hi), 0..255 */
static inline int ovl(int p, int lo, int hi)
{
    int l = p * FX, r = l + FX;
    if (lo > l) l = lo;
    if (hi < r) r = hi;
    return r <= l ? 0 : (r - l) * 255 / FX;
}

/* a square-cornered box: coverage is the row's times the column's */
static void aa_rect(struct RBuf *b, int x0f, int y0f, int x1f, int y1f, rgb_t c, int a)
{
    int x0 = x0f / FX, x1 = (x1f - 1) / FX, y0 = y0f / FX, y1 = (y1f - 1) / FX, x, y;
    int ya = y0 < YT(b) ? YT(b) : y0, yb = y1 > YB(b) ? YB(b) : y1;
    int xa = x0 < XL(b) ? XL(b) : x0, xb = x1 > XR(b) ? XR(b) : x1;
    if (x1f <= x0f || y1f <= y0f) return;
    for (y = ya; y <= yb; y++) {
        int cy = ovl(y, y0f, y1f), ay = DIV255(a * cy);
        if (!ay) continue;
        if (x1 - x0 >= 2) span(b, y, x0 + 1, x1 - 1, c, ay);
        for (x = xa; x <= xb; x++) {
            if (x > x0 && x < x1) { x = x1 - 1; continue; }
            plot(b, x, y, c, DIV255(ay * ovl(x, x0f, x1f)));
        }
    }
}

void rg_rrect(struct RBuf *b, int x0f, int y0f, int x1f, int y1f, int rad, rgb_t c, int a)
{
    int x0 = x0f / FX - 1, x1 = x1f / FX + 1, y0 = y0f / FX - 1, y1 = y1f / FX + 1;
    if (rad <= 0) { aa_rect(b, x0f, y0f, x1f, y1f, c, a); return; }
    int cx = (x0f + x1f) / 2, cy = (y0f + y1f) / 2;
    int hx = (x1f - x0f) / 2 - rad, hy = (y1f - y0f) / 2 - rad;
    int x, y;
    long ro2 = (long)(rad + FX / 2) * (rad + FX / 2);
    long ri2 = rad > FX / 2 ? (long)(rad - FX / 2) * (rad - FX / 2) : -1;
    if (hx < 0) hx = 0;
    if (hy < 0) hy = 0;
    if (y0 < YT(b)) y0 = YT(b);
    if (x0 < XL(b)) x0 = XL(b);
    if (y1 > YB(b)) y1 = YB(b);
    if (x1 > XR(b)) x1 = XR(b);
    for (y = y0; y <= y1; y++) {
        long qy = y * FX + FX / 2 - cy, lim = -1;
        int ia = 1, ib = 0;
        if (qy < 0) qy = -qy;
        qy -= hy;
        /* lim: how far |qx| may go with the pixel still fully covered */
        if (qy <= 0) { if (qy - rad <= -FX) lim = rad - FX; else lim = -FX - 1000000L; }
        else if (qy <= rad - FX) lim = (long)isqrt((long)(rad - FX) * (rad - FX) - qy * qy);
        else lim = -FX - 1000000L;
        if (hx + lim >= 0) {
            long e = hx + lim;
            ia = (int)((cx - e - FX / 2 + FX - 1) / FX);
            ib = (int)((cx + e - FX / 2) / FX);
            if (ia < x0) ia = x0;
            if (ib > x1) ib = x1;
            span(b, y, ia, ib, c, a);
        }
        for (x = x0; x <= x1; x++) {
            long qx, d;
            if (x >= ia && x <= ib) { x = ib; continue; }
            qx = x * FX + FX / 2 - cx;
            if (qx < 0) qx = -qx;
            qx -= hx;
            if (qx <= 0 && qy <= 0) d = (qx > qy ? qx : qy) - rad;
            else {
                long ox = qx > 0 ? qx : 0, oy = qy > 0 ? qy : 0, o2 = ox * ox + oy * oy;
                if (o2 >= ro2) continue;                    /* coverage 0 */
                if (o2 <= ri2) { plot(b, x, y, c, a); continue; }
                d = (long)isqrt(o2) - rad;
            }
            plot(b, x, y, c, DIV255(a * cov(d)));
        }
    }
}

/* polygon: 4 sub-scanlines per pixel row, exact horizontal coverage. The
   edges are sorted by their top, so each sub-scanline only looks at those
   it crosses; the inside of a span adds to a running sum (dif) instead of
   to each pixel. */
void rg_poly(struct RBuf *b, const int *pts, int n, rgb_t c, int a)
{
    int miny = 1 << 30, maxy = -(1 << 30), minx = 1 << 30, maxx = -(1 << 30);
    int i, y, s, ne = 0, nxt = 0, nact = 0, w;
    unsigned char act[96];
    static unsigned short acc[4096];
    static int dif[4097];
    int xs[96];
    struct { int x0, y0, x1, y1; } e[96];
    if (n < 3 || n > 96) return;
    for (i = 0; i < n; i++) {
        if (pts[i * 2] < minx) minx = pts[i * 2];
        if (pts[i * 2] > maxx) maxx = pts[i * 2];
        if (pts[i * 2 + 1] < miny) miny = pts[i * 2 + 1];
        if (pts[i * 2 + 1] > maxy) maxy = pts[i * 2 + 1];
    }
    minx = minx / FX - 1; maxx = maxx / FX + 1;
    if (minx < XL(b)) minx = XL(b);
    if (maxx > XR(b)) maxx = XR(b);
    if (maxx < minx || maxx - minx + 2 > 4096) return;    /* outside the clip, or too wide */
    w = maxx - minx + 1;
    /* the edges, top end first (horizontal ones never cross a sub-scanline) */
    for (i = 0; i < n; i++) {
        int x0 = pts[i * 2], y0 = pts[i * 2 + 1];
        int x1 = pts[((i + 1) % n) * 2], y1 = pts[((i + 1) % n) * 2 + 1], k;
        if (y0 == y1) continue;
        if (y0 > y1) { int t = x0; x0 = x1; x1 = t; t = y0; y0 = y1; y1 = t; }
        for (k = ne; k > 0 && e[k - 1].y0 > y0; k--) e[k] = e[k - 1];
        e[k].x0 = x0; e[k].y0 = y0; e[k].x1 = x1; e[k].y1 = y1;
        ne++;
    }
    for (y = miny / FX - 1; y <= maxy / FX + 1; y++) {
        int run;
        if (y < YT(b) || y > YB(b)) continue;
        memset(acc, 0, (w + 1) * sizeof(acc[0]));
        memset(dif, 0, (w + 1) * sizeof(dif[0]));
        for (s = 0; s < 4; s++) {
            int sy = y * FX + s * (FX / 4) + FX / 8, nx = 0, k;
            /* the active edges: add those starting by here, drop those ended */
            while (nxt < ne && e[nxt].y0 <= sy) act[nact++] = nxt++;
            for (i = 0; i < nact; ) {
                int j = act[i];
                if (e[j].y1 <= sy) { act[i] = act[--nact]; continue; }
                xs[nx++] = e[j].x0 + (int)((long)(sy - e[j].y0) * (e[j].x1 - e[j].x0) / (e[j].y1 - e[j].y0));
                i++;
            }
            for (i = 1; i < nx; i++) {         /* sort */
                int v = xs[i];
                for (k = i; k > 0 && xs[k - 1] > v; k--) xs[k] = xs[k - 1];
                xs[k] = v;
            }
            for (i = 0; i + 1 < nx; i += 2) {  /* even-odd spans */
                int xa = xs[i], xb = xs[i + 1], pa, pb;
                if (xa < minx * FX) xa = minx * FX;
                if (xb > (maxx + 1) * FX) xb = (maxx + 1) * FX;
                if (xb <= xa) continue;
                pa = xa / FX; pb = (xb - 1) / FX;
                if (pa == pb) { acc[pa - minx] += xb - xa; continue; }
                acc[pa - minx] += (pa + 1) * FX - xa;          /* the partial ends */
                acc[pb - minx] += xb - pb * FX;
                dif[pa + 1 - minx] += FX;                      /* the whole pixels between */
                dif[pb - minx] -= FX;
            }
        }
        for (i = 0, run = 0; i < w; i++) {
            int v;
            run += dif[i];
            v = acc[i] + run;
            if (v) plot(b, minx + i, y, c, a * v / (4 * FX));
        }
    }
}

void rg_over(struct RBuf *dst, const struct RBuf *src, const short *row_x0, const short *row_x1)
{
    int x, y;
    for (y = 0; y < dst->h && y < src->h; y++) {
        int xa = row_x0 ? row_x0[y] : 0, xb = row_x1 ? row_x1[y] : src->w - 1;
        const uint32_t *s = src->px + y * src->w;
        uint32_t *d = dst->px + y * dst->w;
        for (x = xa; x <= xb; x++) {
            uint32_t sv = s[x], dv;
            unsigned a = sv >> 24, ia;
            if (!a) continue;
            if (a == 255) { d[x] = sv; continue; }
            ia = 256 - (a + (a >> 7));
            dv = d[x];
            d[x] = 0xff000000UL
                 | ((((sv >> 16) & 255) + (((dv >> 16) & 255) * ia >> 8)) << 16)
                 | ((((sv >> 8) & 255) + (((dv >> 8) & 255) * ia >> 8)) << 8)
                 | (((sv & 255) + ((dv & 255) * ia >> 8)));
        }
    }
}

void rg_over_rect(struct RBuf *dst, const struct RBuf *src, const short *row_x0, const short *row_x1,
                  int rx0, int ry0, int rx1, int ry1)
{
    int x, y;
    if (rx0 < 0) rx0 = 0;
    if (ry0 < 0) ry0 = 0;
    for (y = ry0; y < ry1 && y < dst->h && y < src->h; y++) {
        int xa = row_x0 ? row_x0[y] : 0, xb = row_x1 ? row_x1[y] : src->w - 1;
        const uint32_t *s = src->px + y * src->w;
        uint32_t *d = dst->px + y * dst->w;
        if (xa < rx0) xa = rx0;
        if (xb > rx1 - 1) xb = rx1 - 1;
        for (x = xa; x <= xb; x++) {
            uint32_t sv = s[x], dv;
            unsigned a = sv >> 24, ia;
            if (!a) continue;
            if (a == 255) { d[x] = sv; continue; }
            ia = 256 - (a + (a >> 7));
            dv = d[x];
            d[x] = 0xff000000UL
                 | ((((sv >> 16) & 255) + (((dv >> 16) & 255) * ia >> 8)) << 16)
                 | ((((sv >> 8) & 255) + (((dv >> 8) & 255) * ia >> 8)) << 8)
                 | (((sv & 255) + ((dv & 255) * ia >> 8)));
        }
    }
}

/* ---- text ------------------------------------------------------------ */

#define NGLYPHS 289         /* Latin-1 (191), then Cyrillic (98) */

struct RGlyph {
    unsigned char *a;    /* alpha, w*h; NULL until first use */
    short w, h, x, y;
};

struct RFont {
    const struct FontData *fd;
    const unsigned char *data;      /* the font's run-length data, inflated */
    int px;
    struct RGlyph g[NGLYPHS];
};

static int glyph_index(unsigned char c)
{
    if (c >= 32 && c < 127) return c - 32;
    if (c >= 160) return 95 + (c - 160);
    return '?' - 32;
}

/* the next character of s as a glyph number, moving s on. Text is Latin-1,
   except that AW_WIDE followed by a byte is a Cyrillic letter (see
   shared.h); a pair cut in half ends the text. */
static int next_glyph(const char **s)
{
    unsigned char c = (unsigned char)**s;
    if (c == AW_WIDE) {
        unsigned char n = (unsigned char)(*s)[1];
        if (!n) { (*s)++; return -1; }
        *s += 2;
        n -= AW_WIDE_BASE;
        return n < NGLYPHS - 191 ? 191 + n : '?' - 32;
    }
    (*s)++;
    return glyph_index(c);
}

/* The fonts are kept DEFLATE-packed in the program; each is inflated once,
   when the first RFont of it opens, and freed when the last one closes. */
#define NFONTDATA 4
static struct { const struct FontData *fd; unsigned char *buf; int users; } fdata[NFONTDATA];

static const unsigned char *font_get(const struct FontData *fd)
{
    int i, fr = -1;
    for (i = 0; i < NFONTDATA; i++) {
        if (fdata[i].fd == fd && fdata[i].buf) { fdata[i].users++; return fdata[i].buf; }
        if (!fdata[i].buf && fr < 0) fr = i;
    }
    if (fr < 0) return NULL;
    fdata[fr].buf = malloc(fd->dlen);
    if (!fdata[fr].buf) return NULL;
    if (aw_inflate(fdata[fr].buf, fd->dlen, fd->zdata, fd->zlen) != (long)fd->dlen) {
        free(fdata[fr].buf);
        fdata[fr].buf = NULL;
        return NULL;
    }
    fdata[fr].fd = fd;
    fdata[fr].users = 1;
    return fdata[fr].buf;
}

static void font_put(const struct FontData *fd)
{
    int i;
    for (i = 0; i < NFONTDATA; i++)
        if (fdata[i].fd == fd && fdata[i].buf && --fdata[i].users <= 0) {
            free(fdata[i].buf);
            fdata[i].buf = NULL;
            fdata[i].fd = NULL;
        }
}

struct RFont *rf_open(const struct FontData *fd, int px)
{
    struct RFont *f = calloc(1, sizeof(*f));
    if (!f) return NULL;
    f->data = font_get(fd);
    if (!f->data) { free(f); return NULL; }
    f->fd = fd;
    f->px = px < 4 ? 4 : px;
    return f;
}

void rf_close(struct RFont *f)
{
    int i;
    if (!f) return;
    for (i = 0; i < NGLYPHS; i++) free(f->g[i].a);
    font_put(f->fd);
    free(f);
}

int rf_ascent(struct RFont *f)
{
    return (f->fd->ascent * f->px + f->fd->size / 2) / f->fd->size;
}

int rf_height(struct RFont *f)
{
    return ((f->fd->ascent + f->fd->descent) * f->px + f->fd->size / 2) / f->fd->size;
}

/* Area-weighted resample of one line. Destination sample i covers the
   source span [start + i*step, start + (i+1)*step) (16.16 source pixels);
   whatever falls outside the n source samples counts as empty. Every glyph
   is scaled by exactly the same factor, so stems and heights stay even. */
static void resample(const unsigned char *src, int n, int sstep, unsigned char *dst, int m, int dstep,
                     long start, long step)
{
    int i;
    long lim = (long)n << 16;
    for (i = 0; i < m; i++) {
        long a = start + (long)i * step, e = a + step, sum = 0;
        if (a < 0) a = 0;
        if (e > lim) e = lim;
        while (a < e) {
            long idx = a >> 16, next = (idx + 1) << 16, seg;
            if (next > e) next = e;
            seg = next - a;
            sum += (long)src[idx * sstep] * (seg >> 4);
            a = next;
        }
        sum = (sum + (step >> 5)) / (step >> 4);
        dst[i * dstep] = (unsigned char)(sum > 255 ? 255 : sum);
    }
}

/* light text on a dark background looks thin and patchy with straight
   coverage; lift the middle tones a little (about gamma 1/1.3) */
static const unsigned char *text_gamma(void)
{
    static unsigned char t[256];
    static int ready;
    if (!ready) {
        int i;
        for (i = 0; i < 256; i++) {
            /* x^(1/1.3) without floats: interpolate a 17-point table */
            static const unsigned char k[17] = {0, 30, 52, 70, 88, 104, 120, 135, 150, 164, 178, 191, 204, 217, 230, 243, 255};
            int seg = i >> 4, f = i & 15;
            int v = k[seg] + (k[seg + 1] - k[seg]) * f / 16;
            t[i] = (unsigned char)(i >= 252 ? 255 : v);
        }
        ready = 1;
    }
    return t;
}

static struct RGlyph *glyph(struct RFont *f, int idx)
{
    struct RGlyph *g = &f->g[idx];
    const struct FontGlyph *fg = &f->fd->glyphs[idx];
    unsigned char *full, *tmp;
    const unsigned char *p, *gam = text_gamma();
    int i, n, w, h, size = f->fd->size, x0, y0;
    long step, sx, sy;
    if (g->a || !fg->w) return g;

    /* the glyph's box in destination pixels, from the exact scaled edges */
    step = ((long)size << 16) / f->px;                     /* source px per dest px */
    x0 = (int)(((long)fg->xoff * f->px) >> 0) / size;
    if ((long)fg->xoff * f->px < (long)x0 * size) x0--;    /* floor for negatives */
    y0 = (int)(((long)fg->yoff * f->px) / size);
    if ((long)fg->yoff * f->px < (long)y0 * size) y0--;
    w = (int)((((long)(fg->xoff + fg->w) * f->px) + size - 1) / size) - x0;
    h = (int)((((long)(fg->yoff + fg->h) * f->px) + size - 1) / size) - y0;
    if (w < 1) w = 1;
    if (h < 1) h = 1;
    /* where destination pixel 0 starts, in the glyph's source pixels */
    sx = (((long)x0 * size) << 16) / f->px - ((long)fg->xoff << 16);
    sy = (((long)y0 * size) << 16) / f->px - ((long)fg->yoff << 16);

    full = malloc(fg->w * fg->h);
    tmp = malloc(w * fg->h);
    g->a = malloc(w * h);
    if (!full || !tmp || !g->a) {
        free(full); free(tmp); free(g->a); g->a = NULL;
        return g;
    }
    /* unpack */
    p = f->data + fg->offset;
    n = fg->w * fg->h;
    for (i = 0; i < n;) {
        unsigned char b = *p++;
        if (b & 0x80) {
            int run = (b & 0x3f) + 1, v = (b & 0x40) ? 255 : 0;
            while (run-- && i < n) full[i++] = v;
        } else
            full[i++] = b * 17;
    }
    for (i = 0; i < fg->h; i++) resample(full + i * fg->w, fg->w, 1, tmp + i * w, w, 1, sx, step);
    for (i = 0; i < w; i++) resample(tmp + i, fg->h, w, g->a + i, h, w, sy, step);
    for (i = 0; i < w * h; i++) g->a[i] = gam[g->a[i]];
    free(full);
    free(tmp);
    g->w = w;
    g->h = h;
    g->x = x0;
    g->y = y0;
    return g;
}

static long advance16(struct RFont *f, int idx)
{
    return ((long)f->fd->glyphs[idx].advance * f->px << 16) / f->fd->size;
}

int rf_width(struct RFont *f, const char *s)
{
    long pen = 0;
    while (*s) {
        int idx = next_glyph(&s);
        if (idx >= 0) pen += advance16(f, idx);
    }
    return (int)((pen + 0x8000) >> 16);
}

void rf_text(struct RBuf *b, struct RFont *f, int x, int y, const char *s, int maxw, rgb_t c, int a)
{
    long pen = (long)x << 16, limit = (long)(x + maxw) << 16;
    long dots = advance16(f, glyph_index('.')) * 3;
    int full = rf_width(f, s) <= maxw;
    while (*s) {
        int idx = next_glyph(&s), gx, gy, i, j;
        struct RGlyph *g;
        long adv;
        if (idx < 0) break;
        adv = advance16(f, idx);
        if (!full && pen + adv + dots > limit) {
            /* truncate with "..." */
            int k;
            for (k = 0; k < 3; k++) {
                g = glyph(f, glyph_index('.'));
                if (g->a) {
                    gx = (int)(pen >> 16) + g->x;
                    gy = y + g->y;
                    for (j = 0; j < g->h; j++)
                        for (i = 0; i < g->w; i++)
                            plot(b, gx + i, gy + j, c, DIV255(a * g->a[j * g->w + i]));
                }
                pen += advance16(f, glyph_index('.'));
            }
            return;
        }
        g = glyph(f, idx);
        if (g->a) {
            gx = (int)(pen >> 16) + g->x;
            gy = y + g->y;
            if (a > 0 && gx >= XL(b) && gx + g->w - 1 <= XR(b) && gy >= YT(b) && gy + g->h - 1 <= YB(b)) {
                /* wholly inside: plot() without its checks, and no divide */
                unsigned cr = (c >> 16) & 255, cg = (c >> 8) & 255, cb = c & 255, aa = a > 255 ? 255 : a;
                for (j = 0; j < g->h; j++) {
                    const unsigned char *row = g->a + j * g->w;
                    uint32_t *p = b->px + (gy + j) * b->w + gx;
                    for (i = 0; i < g->w; i++) {
                        unsigned v = row[i], al, a1, ia;
                        uint32_t d;
                        if (!v) continue;
                        v *= aa;
                        al = (v + (v >> 8) + 1) >> 8;       /* aa * row[i] / 255 */
                        if (!al) continue;
                        a1 = al + (al >> 7);
                        ia = 256 - a1;
                        d = p[i];
                        p[i] = ((((d >> 24) * ia >> 8) + al) << 24)
                             | (((((d >> 16) & 255) * ia + cr * a1) >> 8) << 16)
                             | (((((d >> 8) & 255) * ia + cg * a1) >> 8) << 8)
                             | ((((d & 255) * ia + cb * a1) >> 8));
                    }
                }
            } else
                for (j = 0; j < g->h; j++) {
                    const unsigned char *row = g->a + j * g->w;
                    for (i = 0; i < g->w; i++)
                        if (row[i]) plot(b, gx + i, gy + j, c, DIV255(a * row[i]));
                }
        }
        pen += adv;
    }
}
