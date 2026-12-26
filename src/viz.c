/*
 * AmiWave - the Battery Buddy visualiser styles, ported from Viz.kt
 *
 * Integer maths throughout: levels are 0..4096 (1.0), angles 0..255 per
 * turn using the same sine table as the FFT, coordinates in 1/16 pixel.
 */
#include <string.h>
#include "viz.h"
#include "tables.h"

#define N VIZ_BANDS
#define F VIZ_FX
#define ONE 4096

const char *const viz_style_names[VIZ_STYLES] = {
    "LED wall", "Spectrum bars", "Mirror", "Glass tubes", "LED blocks", "Mountain",
    "Oscilloscope", "Radial burst", "Pulse rings", "Moving circles", "Fine analyzer",
    "Classic (peak drop)", "Bars + reflection", "Dot matrix", "Waterfall", "Stereo L / R",
    "VU meters", "Ring spectrum", "Particles"
};

static int isin(int a)   { return aw_sin_q15[a & 255]; }              /* -32767..32767 */
static int icos(int a)   { return aw_sin_q15[(a + 64) & 255]; }
static int imin(int a, int b) { return a < b ? a : b; }
static int imax(int a, int b) { return a > b ? a : b; }
static int iabs(int a) { return a < 0 ? -a : a; }

static unsigned long rnd(struct Viz *v)
{
    v->rnd = v->rnd * 1103515245UL + 12345UL;
    return (v->rnd >> 8) & 0xffff;
}

void viz_init(struct Viz *v)
{
    memset(v, 0, sizeof(*v));
    v->rnd = 7;
}

void viz_step(struct Viz *v, unsigned long now, int playing, const int *bands, const int *peaks)
{
    int i, b = 0, m = 0, h = 0, beat = 0;
    if (!v->now) v->now = now;
    v->now = now;
    v->frame++;

    for (i = 0; i < N; i++) {
        v->lv[i] = bands ? bands[i] : 0;
        v->pk[i] = peaks ? peaks[i] : v->lv[i];
    }
    for (i = 0; i < N; i++) {
        if (i < 6) b += v->lv[i] / 6;
        else if (i < 16) m += v->lv[i] / 10;
        else h += v->lv[i] / 16;
    }
    v->bass = b; v->mid = m; v->tre = h;

    /* beats: the bass jumping above its running average */
    v->hit = v->hit * 80 / 100;                 /* 0.88 per 60 Hz frame, at 25 Hz */
    v->bass_avg += (b - v->bass_avg) / 8;
    if (playing && b > ONE * 22 / 100 && b > v->bass_avg * 13 / 10 && now - v->last_beat > 260) {
        v->last_beat = now;
        v->hit = ONE;
        beat = 1;
    }
    if (beat && v->nrings < 16) { v->ring_r[v->nrings] = 0; v->ring_a[v->nrings] = ONE; v->nrings++; }
    for (i = 0; i < v->nrings;) {
        v->ring_r[i] += 118;
        v->ring_a[i] -= 137;
        if (v->ring_a[i] <= 0) {
            v->nrings--;
            v->ring_r[i] = v->ring_r[v->nrings];
            v->ring_a[i] = v->ring_a[v->nrings];
        } else i++;
    }

    /* waterfall history */
    memmove(v->hist[1], v->hist[0], sizeof(v->hist[0]) * 29);
    for (i = 0; i < N; i++) v->hist[0][i] = (unsigned char)imin(255, v->lv[i] >> 4);
    if (v->nhist < 30) v->nhist++;

    /* VU needles (two channels from the same mono signal, as Battery Buddy does) */
    {
        int t = (int)(now & 0xffffff);
        int tl = playing ? imin(ONE, b * 125 / 100 + iabs(isin((t % 2027) * 256 / 2027)) * 12 / 100 / 8) : 0;
        int tr = playing ? imin(ONE, b * 110 / 100 + iabs(isin((t % 2732) * 256 / 2732 + 41)) * 14 / 100 / 8) : 0;
        v->needle_l += (tl - v->needle_l) * (playing ? 60 : 18) / 100;
        v->needle_r += (tr - v->needle_r) * (playing ? 55 : 18) / 100;
    }

    /* particles rising from the floor */
    if (playing && v->nparts < 70) {
        int k, n = 1 + (v->frame & 1);
        for (k = 0; k < n && v->nparts < 70; k++) {
            struct VizParticle *p = &v->parts[v->nparts++];
            p->x = (int)(rnd(v) * ONE >> 16);
            p->y = ONE;
            p->vy = 40 + (int)(rnd(v) * 100 >> 16) + b * 120 / ONE;
            p->size = F * 3 / 2 + (int)(rnd(v) * 3 * F >> 16);
            p->cp = (int)(rnd(v) * ONE >> 16);
        }
    }
    for (i = 0; i < v->nparts;) {
        struct VizParticle *p = &v->parts[i];
        p->y -= playing ? p->vy : p->vy / 5;
        p->x += isin(p->y / 40 + p->cp / 16) / 2200;
        if (p->y < -ONE / 20) v->parts[i] = v->parts[--v->nparts];
        else i++;
    }
}

/* ---- colours --------------------------------------------------------- */

static uint32_t col(const struct VizColours *c, int u)
{
    /* u = 0 (low, the bottom colour) .. ONE (high, the top colour) */
    int pos, seg, f;
    const unsigned char *a, *b;
    if (u < 0) u = 0;
    if (u > ONE) u = ONE;
    pos = (ONE - u) * 4;
    seg = pos / ONE;
    if (seg > 3) seg = 3;
    f = pos - seg * ONE;
    a = c->grad[seg];
    b = c->grad[seg + 1];
    return ((uint32_t)(a[0] + (b[0] - a[0]) * f / ONE) << 16) |
           ((uint32_t)(a[1] + (b[1] - a[1]) * f / ONE) << 8) |
           (uint32_t)(a[2] + (b[2] - a[2]) * f / ONE);
}

#define WHITE 0xffffffUL
#define BLACK 0x000000UL

/* ---- the styles -------------------------------------------------------- */

void viz_draw(struct Viz *v, const struct VizCanvas *cv, int style, int X, int Y, int W, int H,
              const struct VizColours *cs, const short *wave)
{
    void *cx = cv->ctx;
    int pad = imax(2, H / 20);
    int x0 = (X + pad) * F, y0 = (Y + pad) * F;
    int iw = (W - pad * 2) * F, ih = (H - pad * 2) * F;
    int bot = y0 + ih;                       /* the floor */
    int Wf = W * F, Hf = H * F, Xf = X * F, Yf = Y * F;
    int d = imax(F, H * F / 120);            /* "dp" */
    int t = (int)(v->now & 0xffffff);
    int i, k;
    uint32_t cap = cs->cap;

    switch (style) {
    case 1:     /* spectrum bars */
        for (i = 0; i < N; i++) {
            int bw = iw / N, x = x0 + i * bw, h = v->lv[i] * (ih / F) / ONE * F, w = bw - bw * 22 / 100;
            int py = bot - v->pk[i] * (ih / F) / ONE * F;
            cv->rect(cx, x, bot - imax(h, 2 * F), x + w, bot, col(cs, i * ONE / N), 255);
            cv->rect(cx, x, py - 3 * d, x + w, py - d, cap, 255);
        }
        break;

    case 2: {   /* mirror */
        int mid = Yf + Hf / 2;
        for (i = 0; i < N; i++) {
            int bw = iw / N, x = x0 + i * bw, w = bw - bw * 22 / 100;
            int h = v->lv[i] * (Hf * 46 / 100 / F) / ONE * F, ph = v->pk[i] * (Hf * 46 / 100 / F) / ONE * F;
            uint32_t c = col(cs, i * ONE / N);
            cv->rect(cx, x, mid - h, x + w, mid, c, 255);
            cv->rect(cx, x, mid, x + w, mid + h, c, 102);
            cv->rect(cx, x, mid - ph - 3 * d, x + w, mid - ph - d, cap, 255);
        }
        break;
    }

    case 3: {   /* glass tubes */
        int n = 24, bw = iw / n, w = bw * 78 / 100;
        for (i = 0; i < n; i++) {
            int x = x0 + i * bw, h = imax(w, v->lv[i * N / n] * (ih / F) / ONE * F);
            uint32_t c = col(cs, i * ONE / n);
            cv->rrect(cx, x, y0, x + w, bot, w / 2, WHITE, 18);
            cv->rrect(cx, x, bot - h, x + w, bot, w / 2, c, 255);
            cv->rrect(cx, x + w * 20 / 100, bot - h + w / 4, x + w * 40 / 100, bot - w / 4, w / 10, WHITE, 115);
        }
        break;
    }

    case 4: {   /* LED blocks */
        int n = 24, rows = 8, bw = iw / n, w = bw * 78 / 100, rh = ih / rows;
        for (i = 0; i < n; i++) {
            int on = (v->lv[i * N / n] * rows + ONE / 2) / ONE;
            for (k = 0; k < rows; k++) {
                int yb = bot - k * rh;
                if (k < on) cv->rrect(cx, x0 + i * bw, yb - rh + 3 * d / 2, x0 + i * bw + w, yb - 3 * d / 2, 2 * d, col(cs, k * ONE / (rows - 1)), 255);
                else cv->rrect(cx, x0 + i * bw, yb - rh + 3 * d / 2, x0 + i * bw + w, yb - 3 * d / 2, 2 * d, WHITE, 15);
            }
        }
        break;
    }

    case 5: {   /* mountain */
        int px[N], py[N];
        for (i = 0; i < N; i++) {
            px[i] = x0 + (2 * i + 1) * iw / (2 * N);
            py[i] = bot - (v->lv[i] * 92 / 100 + ONE * 2 / 100) * (ih / F) / ONE * F;
        }
        /* filled slices, each in its own colour (Battery Buddy uses a gradient) */
        for (i = 0; i < N - 1; i++) {
            /* the slice's square lower part as a box (fast), the slanted
               top as a polygon */
            int q[8], ym = imax(py[i], py[i + 1]);
            uint32_t c = col(cs, i * ONE / N);
            if (py[i] != py[i + 1]) {
                q[0] = px[i]; q[1] = py[i]; q[2] = px[i + 1]; q[3] = py[i + 1];
                q[4] = px[i + 1]; q[5] = ym; q[6] = px[i]; q[7] = ym;
                cv->poly(cx, q, 4, c, 140);
            }
            if (bot > ym) cv->rect(cx, px[i], ym, px[i + 1], bot, c, 140);
        }
        for (i = 0; i < N - 1; i++)
            cv->line(cx, px[i], py[i], px[i + 1], py[i + 1], d, col(cs, i * ONE / N), 255);
        break;
    }

    case 6: {   /* oscilloscope: the real waveform */
        int n = 96, prevx = 0, prevy = 0;
        for (k = 0; k < 2; k++)
            for (i = 0; i <= n; i++) {
                int x = x0 + i * iw / n;
                int s = wave ? wave[imin(255, i * 255 / n)] : 0;
                int y = Yf + Hf / 2 - (long)s * (Hf * 45 / 100) / 32768;
                if (i) {
                    if (k == 0) cv->line(cx, prevx, prevy, x, y, 7 * d / 2, col(cs, i * ONE / n), 50);
                    else cv->line(cx, prevx, prevy, x, y, 5 * d / 4, col(cs, i * ONE / n), 255);
                }
                prevx = x; prevy = y;
            }
        break;
    }

    case 7: {   /* radial burst */
        int ccx = Xf + Wf / 2, ccy = Yf + Hf / 2, mn = imin(Wf, Hf);
        int r0 = mn * 20 / 100, r1 = mn * 46 / 100, M = 48;
        for (i = 0; i < M; i++) {
            int ang = i * 256 / M + t / 98;
            int vv = v->lv[i < M / 2 ? i % N : (M - 1 - i) % N];
            int r2 = r0 + (long)vv * (r1 - r0) / ONE + 2 * F;
            cv->line(cx, ccx + (long)icos(ang) * r0 / 32768, ccy + (long)isin(ang) * r0 / 32768,
                     ccx + (long)icos(ang) * r2 / 32768, ccy + (long)isin(ang) * r2 / 32768,
                     imax(F, mn * 35 / 1000) / 2, col(cs, i * ONE / M), 255);
        }
        cv->disc(cx, ccx, ccy, r0 * 7 / 10 * (ONE + v->bass / 4) / ONE, col(cs, ONE / 2), 64 + v->bass * 128 / ONE);
        break;
    }

    case 8: {   /* pulse rings */
        int ccx = Xf + Wf / 2, ccy = Yf + Hf / 2, mx = imax(Wf, Hf) * 55 / 100;
        for (i = 0; i < v->nrings; i++)
            cv->ring(cx, ccx, ccy, (long)v->ring_r[i] * mx / ONE, 5 * d / 2, col(cs, ONE - v->ring_a[i]), imax(0, v->ring_a[i]) * 230 / ONE);
        cv->disc(cx, ccx, ccy, imin(Wf, Hf) * (9 + 7 * v->bass / ONE) / 100, col(cs, ONE * 3 / 10), 255);
        break;
    }

    case 9: {   /* moving circles */
        int K = 7, mn = imin(Wf, Hf);
        for (i = 0; i < K; i++) {
            int lvl = i < 3 ? v->bass : i < 5 ? v->mid : v->tre;
            int px = Xf + Wf * (10 + 80 * (2 * i + 1) / (2 * K)) / 100 + (long)isin(t / 7 + i * 53) * (Wf * 4 / 100) / 32768;
            int py = Yf + Hf / 2 + (long)isin(t / 5 + i * 85) * (Hf * 22 / 100) / 32768;
            int rad = mn * (8 + 26 * lvl / ONE * (100 - i * 5) / 100) / 100;
            cv->disc(cx, px, py, rad, col(cs, i * ONE / (K - 1)), 204);
            cv->disc(cx, px - rad * 3 / 10, py - rad * 3 / 10, rad * 3 / 10, WHITE, 90);
        }
        break;
    }

    case 10: {  /* fine analyzer */
        int D = 64, dw = iw / D;
        for (i = 0; i < D; i++) {
            int vv = v->lv[imin(N - 1, i * N / D)] * (85 * ONE + 15 * isin(i * 77 + t / 4) / 8) / (100 * ONE);
            int hh = imax(3 * d / 2, vv * (ih / F) / ONE * F);
            cv->rect(cx, x0 + i * dw, bot - hh, x0 + i * dw + imax(F, dw - d), bot, col(cs, i * ONE / D), 255);
        }
        break;
    }

    case 11: {  /* classic (peak drop) */
        int cw = iw / N, rows = 14, rh = ih / rows;
        for (i = 0; i < N; i++) {
            int on = (v->lv[i] * rows + ONE / 2) / ONE, pp = imin(rows, (v->pk[i] * rows + ONE / 2) / ONE);
            for (k = 0; k < on; k++)
                cv->rect(cx, x0 + i * cw, bot - (k + 1) * rh + d, x0 + i * cw + cw - 2 * d, bot - k * rh - d,
                         col(cs, k * ONE / (rows - 1)), 255);
            if (pp > 0) cv->rect(cx, x0 + i * cw, bot - pp * rh - d, x0 + i * cw + cw - 2 * d, bot - pp * rh + d, cap, 255);
        }
        break;
    }

    case 12: {  /* bars + reflection */
        int base = Yf + Hf * 64 / 100, bw = iw / N;
        for (i = 0; i < N; i++) {
            int h = v->lv[i] * ((base - y0) / F) / ONE * F;
            uint32_t c = col(cs, i * ONE / N);
            cv->rect(cx, x0 + i * bw, base - imax(h, 2 * F), x0 + i * bw + bw - 5 * d / 2, base, c, 255);
            cv->rect(cx, x0 + i * bw, base + 2 * d, x0 + i * bw + bw - 5 * d / 2,
                     base + 2 * d + imin(h * 55 / 100, Yf + Hf - base - pad * F), c, 82);
        }
        cv->rect(cx, x0, base, x0 + iw, base + d, WHITE, 64);
        break;
    }

    case 13: {  /* dot matrix */
        int cols = 32, rows = 7, cw = iw / cols, rh = ih / rows, rd = imin(cw, rh) * 36 / 100;
        for (i = 0; i < cols; i++) {
            int on = (v->lv[i * N / cols] * rows + ONE / 2) / ONE;
            for (k = 0; k < rows; k++) {
                int ccx = x0 + i * cw + cw / 2, ccy = bot - k * rh - rh / 2;
                if (k < on) cv->disc(cx, ccx, ccy, rd, col(cs, k * ONE / (rows - 1)), 255);
                else cv->disc(cx, ccx, ccy, rd, WHITE, 18);
            }
        }
        break;
    }

    case 14: {  /* waterfall */
        int cw = iw / N, rh = ih / 30, j;
        for (j = 0; j < v->nhist; j++)
            for (i = 0; i < N; i++) {
                int q = v->hist[j][i] * 16;      /* 0..4080 */
                if (q < ONE * 3 / 100) continue;
                cv->rect(cx, x0 + i * cw, y0 + j * rh, x0 + i * cw + cw - F / 2, y0 + j * rh + rh - F / 2,
                         col(cs, q), imin(255, q * 280 / ONE) * (36 - j) / 36);
            }
        break;
    }

    case 15: {  /* stereo L / R */
        int hh = ih / 2 - 3 * d, segs = 26, sw = iw / segs, ch;
        for (ch = 0; ch < 2; ch++) {
            int lvl = ch ? v->needle_r : v->needle_l, yy = y0 + ch * (hh + 6 * d);
            int wob = 80 * ONE / 100 + (iabs(isin(t / 20 + ch * 82)) * 20 / 100) / 8;
            for (i = 0; i < segs; i++) {
                int lit = (long)i * ONE / segs < (long)lvl * wob / ONE;
                cv->rrect(cx, x0 + i * sw, yy, x0 + i * sw + sw - 5 * d / 2, yy + hh, 3 * d,
                          lit ? col(cs, i * ONE / segs) : WHITE, lit ? 255 : 18);
            }
            if (cv->text) cv->text(cx, Xf + 2 * d, yy + hh / 2, ch ? "R" : "L", cap, 180);
        }
        break;
    }

    case 16: {  /* VU meters */
        int m2;
        for (m2 = 0; m2 < 2; m2++) {
            int mw = (Wf - pad * F * 3) / 2, mx = Xf + pad * F + m2 * (mw + pad * F);
            int pxv = mx + mw / 2, pyv = Yf + pad * F + (Hf - pad * F * 2) * 98 / 100;
            int R = imin(mw * 46 / 100, (Hf - pad * F * 2) * 85 / 100), tk, nv, na;
            cv->rrect(cx, mx, Yf + pad * F, mx + mw, Yf + Hf - pad * F, 10 * d, 0xfff0c8UL, 36);
            for (tk = 0; tk <= 10; tk++) {
                int aa = 128 + 28 + 72 * tk / 10;      /* 1.22..1.78 pi */
                int big = tk % 5 == 0;
                int r_in = R * 84 / 100, r_out = big ? R : R * 92 / 100;
                cv->line(cx, pxv + (long)icos(aa) * r_in / 32768, pyv + (long)isin(aa) * r_in / 32768,
                         pxv + (long)icos(aa) * r_out / 32768, pyv + (long)isin(aa) * r_out / 32768,
                         3 * d / 4, tk > 7 ? 0xff4a3aUL : WHITE, 178);
            }
            nv = m2 ? v->needle_r : v->needle_l;
            na = 128 + 28 + 72 * nv / ONE;
            cv->line(cx, pxv, pyv, pxv + (long)icos(na) * (R * 95 / 100) / 32768, pyv + (long)isin(na) * (R * 95 / 100) / 32768,
                     d * 11 / 10, col(cs, ONE * 9 / 10), 255);
            if (cv->text) cv->text(cx, pxv, Yf + pad * F + 8 * d, m2 ? "R" : "L", cap, 180);
        }
        break;
    }

    case 17: {  /* ring spectrum */
        int ccx = Xf + Wf / 2, ccy = Yf + Hf / 2, mn = imin(Wf, Hf);
        int r0 = mn * 24 / 100, r1 = mn * 20 / 100, M2 = 64, pts[2 * 64];
        for (i = 0; i < M2; i++) {
            int a3 = i * 256 / M2 - 64 + t / 167;
            int vv = v->lv[imin(N - 1, (i < M2 / 2 ? i : M2 - i) * N / (M2 / 2))];
            int r4 = r0 + (long)vv * r1 / ONE;
            pts[i * 2] = ccx + (long)icos(a3) * r4 / 32768;
            pts[i * 2 + 1] = ccy + (long)isin(a3) * r4 / 32768;
        }
        cv->poly(cx, pts, M2, col(cs, ONE / 2), 80);
        for (i = 0; i < M2; i++) {
            int j = (i + 1) % M2;
            cv->line(cx, pts[i * 2], pts[i * 2 + 1], pts[j * 2], pts[j * 2 + 1], 5 * d / 4, col(cs, i * ONE / M2), 255);
        }
        break;
    }

    case 18: {  /* particles */
        int fh;
        for (i = 0; i < v->nparts; i++) {
            struct VizParticle *p = &v->parts[i];
            int a = imin(255, (p->y * 13 / 10 + ONE / 5) * 255 / ONE);
            if (a <= 0) continue;
            cv->disc(cx, x0 + (long)p->x * iw / ONE, Yf + (long)p->y * Hf / ONE,
                     p->size * d / F * (ONE + v->bass * 8 / 10) / ONE, col(cs, p->cp), a);
        }
        fh = 3 * d + v->bass * 8 / ONE * d;
        cv->rect(cx, x0, bot - fh, x0 + iw, bot, col(cs, ONE / 5), 140);
        break;
    }
    }
}
