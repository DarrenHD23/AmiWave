/*
 * The Fractals' sums (tools/fractal.h, tools/fractalcalc.h) on this machine:
 * every type worked out with floats and with integers, compared and drawn,
 * checked for overruns with -fsanitize=address,undefined. Writes PPM pictures
 * if given a name.
 *   gcc -fsanitize=address,undefined -Isrc -o t dsp/fractaltest.c -lm && ./t [out.ppm]
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>
#include <stdint.h>
typedef uint32_t ULONG; typedef int32_t LONG; typedef uint16_t UWORD; typedef int16_t WORD; typedef uint8_t UBYTE;
#include "../tools/fractal.h"
#define FC_NAME calc_float
#define FC_FLOAT
#include "../tools/fractalcalc.h"
#define FC_NAME calc_int
#include "../tools/fractalcalc.h"

static float fl(ULONG b) { float f; memcpy(&f, &b, 4); return f; }

int main(int argc, char **argv)
{
    static UWORD g1[GW_MAX * GH_MAX], g2[GW_MAX * GH_MAX];
    enum { W = 200, H = 150, COLS = 8 };
    int rows = (NTYPES * 2 + COLS - 1) / COLS, k, i, l, bad = 0;
    ULONG *sheet = calloc(COLS * rows * W * H, 4), lut[NLUT];
    struct Frac f; struct FJob j; struct Beat b; struct FView v;
    memset(&f, 0, sizeof f);
    for (i = -40; i < 40; i++) {
        if (fabs(fl(ieee(i * 12345, 20)) - i * 12345 / 1048576.0) > 1e-6) bad++;
        if (unieee(ieee(i * 12345, 20), 20) != i * 12345) bad++;
    }
    for (i = 1; i < 60000; i += 7) if (fabs(log2q(i) / 256.0 - log2(i)) > 0.01) bad++;
    for (i = 0; i < 65536 * 9; i += 777) if (fabs(zoomed(Q28(2.5), i) / (Q28(2.5) * pow(2, -i / 65536.0)) - 1) > 4e-4) bad++;
    if (bad) printf("the basic sums: %d wrong\n", bad);
    /* any type, size, view, zoom and pixel size stays inside its buffers */
    for (k = 0; k < 300; k++) {
        const struct FType *t = &ftype[k % NTYPES];
        int gw = GW_MIN + rand() % ((GW_MAX - GW_MIN) / 2 + 1) * 2, gh = 32 + rand() % ((GH_MAX - 32) / 2 + 1) * 2;
        int w = 1 + rand() % 700, h = 1 + rand() % 500, s = 1 + rand() % 4, turns = 2 + rand() % (TURNS_MAX - 1), sym = k & 1;
        ULONG *in = malloc(gw * 6 * gh), *p = malloc(w * h * 4);
        UBYTE lu[NLUT] = { 0 }, *p1 = malloc(w * h);
        v.x = rand() % Q28(3) - Q28(1.5); v.y = rand() % Q28(3) - Q28(1.5); v.rot = rand() & 0xffffff;
        v.h = zoomed(t->h, rand() % (9 * 65536));
        make_tables(t);
        make_job(&j, t, gw, gh, &v, t->cx, t->cy, turns, sym);
        if (k % 10 < 4) for (l = 0; l < (int)j.lines + 2; l++) (k & 2 ? calc_int : calc_float)(&j, l, in + l * (gw + gw / 2));
        else for (i = 0; i < gw * 3 / 2 * gh; i++) in[i] = rand() * 3u;
        f.was = g1; f.now = g2; f.gw = gw; f.gh = gh;
        take_grid(g1, in, gw, gh, turns, t->kernel, sym); take_grid(g2, in, gw, gh, turns, t->kernel, sym);
        draw_pixels(&f, rand() % 257, rand() % 20000, rand() - (1 << 30), rand() - (1 << 30), w, h, s, lut, p, NULL, NULL, w);
        draw_pixels(&f, rand() % 257, rand() % 20000, rand() - (1 << 30), rand() - (1 << 30), w, h, s, NULL, NULL, lu, p1, w);
        free(in); free(p); free(p1);
    }
    for (k = 0; k < NTYPES * 2; k++) {          /* each at first, and where it flies to */
        const struct FType *t = &ftype[k / 2];
        int gw = 128, gh = 96, x = k % COLS * W, y = k / COLS * H, turns = t->turns, same = 0, sym;
        ULONG *in = malloc(gw * 6 * gh);
        LONG cx = t->cx, cy = t->cy;
        v.x = v.y = 0; v.h = t->h; v.rot = t->flags & F_TURN ? 3000 : 0;
        if (t->flags & F_POINT) { v.x = t->cx; v.y = t->cy; }
        if (t->flags & F_HEART) { cx = Q28(-0.77); cy = Q28(0.12); }
        if (k & 1) {
            if (t->flags & F_POINT) { v.x = t->spot[0].x; v.y = t->spot[0].y; v.h = zoomed(t->h, t->spot[0].deep * 4096L); turns += t->spot[0].deep / 2; }
            else v.h = zoomed(t->h, t->deep * 4096L);
            if (turns > TURNS_MAX) turns = TURNS_MAX;
        }
        sym = t->flags & F_SYM && !(t->flags & F_POINT);
        make_tables(t);
        make_job(&j, t, gw, gh, &v, cx, cy, turns, sym);
        for (l = 0; l < (int)j.lines + 2; l++) calc_float(&j, l, in + l * (gw + gw / 2));
        take_grid(g1, in, gw, gh, turns, t->kernel, sym);
        for (l = 0; l < (int)j.lines + 2; l++) calc_int(&j, l, in + l * (gw + gw / 2));
        take_grid(g2, in, gw, gh, turns, t->kernel, sym);
        for (i = 0; i < gw * gh; i++) same += abs(g1[i] - g2[i]) < 3000;
        if (!(k & 1)) {
            printf("%-16s integers like floats: %d%%\n", t->name, same * 100 / (gw * gh));
            if (same * 100 / (gw * gh) < (t->kernel == K_NEWTON ? 60 : 45)) bad++;
        }
        f.was = f.now = argc > 2 ? g2 : g1; f.gw = gw; f.gh = gh;
        for (i = 0; i < NLUT; i++) { int a, c; shade(i, t, k * 90, k & 1 ? 200 : 0, 256, &a, &c); lut[i] = theme_rgb(k / 2 % NTHEMES, a, c); }
        draw_pixels(&f, 256, 4096, 0, 0, W, H, 1, lut, sheet + y * W * COLS + x, NULL, NULL, W * COLS);
        free(in);
    }
    /* 120 beats a minute: heard, and none made up */
    { int hits = 0; memset(&b, 0, sizeof b);
      for (i = 0; i < 1000; i++) hits += beat_feed(&b, 2000 + (i * 10 % 125 < 10 ? 6000 : 0) + rand() % 500);
      printf("beats: %d of 80\n", hits); if (hits < 72 || hits > 84) bad++;
      hits = 0; for (i = 0; i < 1000; i++) hits += beat_feed(&b, 3000 + rand() % 300); if (hits > 3) bad++; }
    if (argc > 1) {
        FILE *o = fopen(argv[1], "wb");
        fprintf(o, "P6 %d %d 255\n", W * COLS, H * rows);
        for (i = 0; i < COLS * rows * W * H; i++) { fputc(sheet[i] >> 16, o); fputc(sheet[i] >> 8, o); fputc(sheet[i], o); }
        fclose(o);
    }
    free(sheet);
    printf("The Fractals' sums, %d types: %s\n", NTYPES, bad ? "WRONG" : "ok");
    return bad != 0;
}
