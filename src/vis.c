/*
 * AmiWave - LED spectrum analyser
 *
 * A 256 point fixed-point FFT (no FPU needed) turned into log-spaced
 * LED bars with falling peak caps, like a classic hi-fi analyser.
 */
#include "vis.h"
#include "tables.h"

#define N AW_FFT_N

static long fre[N], fim[N];

static void fft256(long *re, long *im)
{
    int i, j, m, len, half, step, k;

    /* bit reversal */
    for (i = 0, j = 0; i < N; i++) {
        if (i < j) {
            long t = re[i]; re[i] = re[j]; re[j] = t;
            t = im[i]; im[i] = im[j]; im[j] = t;
        }
        m = N >> 1;
        while (m >= 1 && j >= m) { j -= m; m >>= 1; }
        j += m;
    }

    /* butterflies, halving every stage so nothing overflows */
    for (len = 2; len <= N; len <<= 1) {
        half = len >> 1;
        step = N / len;
        for (i = 0; i < N; i += len) {
            for (k = 0; k < half; k++) {
                long wr = aw_sin_q15[(k * step + N / 4) & (N - 1)];
                long wi = -aw_sin_q15[(k * step) & (N - 1)];
                int a = i + k, b = a + half;
                long tr = (re[b] * wr - im[b] * wi) >> 15;
                long ti = (re[b] * wi + im[b] * wr) >> 15;
                long ar = re[a], ai = im[a];
                re[b] = (ar - tr) >> 1;
                im[b] = (ai - ti) >> 1;
                re[a] = (ar + tr) >> 1;
                im[a] = (ai + ti) >> 1;
            }
        }
    }
}

/* log2(x) with 3 fractional bits */
static int ilog2_8(unsigned long x)
{
    int p = 0;
    unsigned long t = x;
    if (x < 1) return 0;
    while (t > 1) { t >>= 1; p++; }
    if (p >= 3) return p * 8 + (int)((x >> (p - 3)) & 7);
    return p * 8 + (int)((x << (3 - p)) & 7);
}

void vis_setup(struct VisState *v, int nbars, int nrows)
{
    int b;
    if (nbars > VIS_MAX_BARS) nbars = VIS_MAX_BARS;
    if (nbars < 1) nbars = 1;
    v->nbars = nbars;
    v->nrows = nrows;
    /* quadratic spacing from bin 1 to bin 100 (~17 kHz at 44.1 kHz, where MP3 stops):
       close to logarithmic without needing pow() */
    for (b = 0; b <= nbars; b++) {
        long e = 1 + ((long)b * b * 99L) / ((long)nbars * nbars);
        if (b > 0 && e <= v->edge[b - 1]) e = v->edge[b - 1] + 1;
        v->edge[b] = (int)e;
    }
    for (b = 0; b < VIS_MAX_BARS; b++) {
        v->level[b] = 0;
        v->peak[b] = 0;
        v->hold[b] = 0;
    }
}

/* how often a second the bars are moved on: 25 on the Amiga; the desktop
   and phone versions draw 50 pictures a second and move them in half steps,
   so they rise and fall at the same speed, just more finely */
int vis_rate = 25;

static void apply(struct VisState *v, int b, long target)
{
    long max = (long)v->nrows << 8;
    int fine = vis_rate >= 50;
    if (target > max) target = max;
    if (target < 0) target = 0;

    if (target > v->level[b]) {
        if (fine) v->level[b] = (v->level[b] + target) >> 1;   /* two of these: the same rise */
        else v->level[b] = (v->level[b] + target * 3) >> 2;      /* quick rise */
    } else {
        long fall = 70 + (v->level[b] >> 4);                     /* fall */
        v->level[b] -= fine ? fall >> 1 : fall;
        if (v->level[b] < target) v->level[b] = target;
    }

    if (v->level[b] >= v->peak[b]) {
        v->peak[b] = v->level[b];
        v->hold[b] = fine ? 28 : 14;
    } else if (v->hold[b] > 0) {
        v->hold[b]--;
    } else {
        v->peak[b] -= fine ? 14 : 28;
        if (v->peak[b] < v->level[b]) v->peak[b] = v->level[b];
    }
}

int vis_half_fft;

void vis_update_spectrum(struct VisState *v, const short *samples)
{
    static long last_rows[VIS_MAX_BARS];
    int i, b;
    v->frame++;

    /* every other picture: the bars move on from the last spectrum (they
       still rise and fall smoothly), and the FFT's time is halved */
    if (vis_half_fft && (v->frame & 1)) {
        for (b = 0; b < v->nbars; b++) apply(v, b, last_rows[b]);
        return;
    }

    for (i = 0; i < N; i++) {
        /* window and scale to 14 bits */
        fre[i] = ((long)samples[i] * aw_hann_q15[i]) >> 17;
        fim[i] = 0;
    }
    fft256(fre, fim);

    for (b = 0; b < v->nbars; b++) {
        unsigned long best = 0;
        int lg;
        long rows;
        for (i = v->edge[b]; i < v->edge[b + 1] && i < N / 2; i++) {
            long r = fre[i] < 0 ? -fre[i] : fre[i];
            long q = fim[i] < 0 ? -fim[i] : fim[i];
            unsigned long mag = (r > q) ? (unsigned long)(r + (q >> 1))
                                        : (unsigned long)(q + (r >> 1));
            if (mag > best) best = mag;
        }
        /* about 60 dB of range, tilted up towards the treble */
        lg = ilog2_8(best) + (b * 14) / v->nbars;
        rows = ((long)(lg - 10) * v->nrows << 8) / 78;
        last_rows[b] = rows;
        apply(v, b, rows);
    }
}

void vis_update_levels(struct VisState *v, const long *lg8)
{
    int b;
    v->frame++;
    for (b = 0; b < v->nbars; b++) {
        /* band sums already rise towards the treble: a smaller tilt */
        long lg = lg8[b] + (b * 6) / v->nbars;
        apply(v, b, ((long)(lg - 10) * v->nrows << 8) / 78);
    }
}

void vis_update_idle(struct VisState *v)
{
    int b;
    v->frame++;
    for (b = 0; b < v->nbars; b++) {
        long s = aw_sin_q15[(v->frame * 3 + b * 13) & (N - 1)];
        long s2 = aw_sin_q15[(v->frame * 2 + b * 29 + 70) & (N - 1)];
        long h = 1 * 256 + ((s + 32768L) * (v->nrows * 40L) >> 16)
                         + ((s2 + 32768L) * (v->nrows * 24L) >> 16);
        apply(v, b, h);
    }
}

void vis_update_fall(struct VisState *v)
{
    int b;
    v->frame++;
    for (b = 0; b < v->nbars; b++) apply(v, b, 0);
}

int vis_bar_rows(const struct VisState *v, int bar)
{
    return (int)((v->level[bar] + 128) >> 8);
}

int vis_peak_row(const struct VisState *v, int bar)
{
    return (int)((v->peak[bar] + 128) >> 8);
}

void vis_update_bins(struct VisState *v, const unsigned char *bins)
{
    int b, i;
    v->frame++;
    for (b = 0; b < v->nbars; b++) {
        int best = 0, lg;
        for (i = v->edge[b]; i < v->edge[b + 1] && i < 128; i++)
            if (bins[i] > best) best = bins[i];
        lg = best ? best + (b * 14) / v->nbars : 0;
        apply(v, b, ((long)(lg - 10) * v->nrows << 8) / 78);
    }
}
