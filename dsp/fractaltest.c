/*
 * DSP Fractal's sums (tools/fractal.h) on this machine: the jobs it makes are
 * worked out here as the DSP does and drawn, checked for overruns with
 * -fsanitize=address,undefined. Writes a PPM picture if given a name.
 *   gcc -fsanitize=address,undefined -Isrc -o t dsp/fractaltest.c -lm && ./t [out.ppm]
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>
#include <stdint.h>
typedef uint32_t ULONG; typedef int32_t LONG; typedef uint16_t UWORD; typedef int16_t WORD; typedef uint8_t UBYTE;
#include "../tools/fractal.h"

static float fl(ULONG b) { float f; memcpy(&f, &b, 4); return f; }
static ULONG bi(float f) { ULONG b; memcpy(&b, &f, 4); return b; }
static double turns;

static void dsp(const struct FJob *j, ULONG *out)
{
    int i, l, w = j->points + 2, h = j->lines + 2;
    float lx = fl(j->x), ly = fl(j->y), cx = fl(j->cx), cy = fl(j->cy);
    for (l = 0; l < h; l++) {
        WORD *c = (WORD *)(out + w);
        float px = lx, py = ly;
        for (i = 0; i < w; i++) {
            float x, y, m = 0; int n, k;
            px += fl(j->dxx); py += fl(j->dxy); x = px; y = py;
            for (n = 0; n < TURNS; n++) {
                m = x * x + y * y; turns++;
                if (m >= 16) break;
                for (k = 0; k < 2; k++) { float q = x * x - y * y + cx; y = 2 * x * y + cy; x = q; }
            }
            out[i] = bi(m); c[i] = (WORD)(n < TURNS ? TURNS - 2 - n : -5);
        }
        lx += fl(j->dyx); ly += fl(j->dyy); out += w + w / 2;
    }
}

int main(int argc, char **argv)
{
    static UWORD g1[GW_MAX * GH_MAX], g2[GW_MAX * GH_MAX];
    int cols = 4, rows = 3, W = 320, H = 240, k, i, bad = 0;
    ULONG *sheet = calloc(cols * rows * W * H, 4), lut[NLUT];
    struct Frac f; struct FJob j; struct Beat b;
    double worst = 0, sum = 0;
    memset(&f, 0, sizeof f);
    make_tables();
    for (i = -40; i < 40; i++) if (fabs(fl(ieee(i * 12345, 20)) - i * 12345 / 1048576.0) > 1e-6) bad++;
    for (i = 1; i < 60000; i += 7) if (fabs(log2q(i) / 256.0 - log2(i)) > 0.01) bad++;
    /* any size, zoom and pixel size stays inside its buffers */
    for (k = 0; k < 400; k++) {
        int gw = GW_MIN + rand() % ((GW_MAX - GW_MIN) / 2 + 1) * 2, gh = 32 + rand() % ((GH_MAX - 32) / 2 + 1) * 2;
        int w = 1 + rand() % 700, h = 1 + rand() % 500, s = 1 + rand() % 4;
        ULONG *in = malloc(gw * 6 * (gh / 2)), *p = malloc(w * h * 4);
        UBYTE lu[NLUT] = { 0 }, *p1 = malloc(w * h);
        make_job(&j, gw, gh, rand() & 65535, 4096 + rand() % 600, rand() & 65535);
        if (k % 20 == 0) dsp(&j, in); else for (i = 0; i < gw * 3 / 2 * (gh / 2); i++) in[i] = rand() * 3u;
        f.was = g1; f.now = g2; f.gw = gw; f.gh = gh;
        take_grid(g1, in, gw, gh); take_grid(g2, in, gw, gh);
        draw_pixels(&f, rand() % 257, 4096 + rand() % 1200, w, h, s, lut, p, NULL, NULL, w);
        draw_pixels(&f, rand() % 257, 4096 + rand() % 1200, w, h, s, NULL, NULL, lu, p1, w);
        free(in); free(p); free(p1);
    }
    for (k = 0; k < cols * rows; k++) {
        int gw = 136, gh = 102, x, y, th = k % NTHEMES;
        ULONG *in = malloc(gw * 6 * (gh / 2));
        make_job(&j, gw, gh, 3000 + k * 5200, 4096 + 100 + (k % 3) * 150, k * 1500);
        turns = 0; dsp(&j, in);
        { double ms = (turns * 12 + gw * gh / 2 * 9.0) / 12500.0; sum += ms; if (ms > worst) worst = ms; }
        take_grid(g1, in, gw, gh); f.was = f.now = g1; f.gw = gw; f.gh = gh;
        for (i = 0; i < NLUT; i++) { int a, c; shade(i, k * 90, k % 2 ? 200 : 0, &a, &c); lut[i] = theme_rgb(th, a, c); }
        x = k % cols * W; y = k / cols * H;
        draw_pixels(&f, 256, 4096 + (k % 2) * 400, W, H, 1, lut, sheet + y * W * cols + x, NULL, NULL, W * cols);
        free(in);
    }
    /* 120 beats a minute: heard, and none made up */
    { int hits = 0; memset(&b, 0, sizeof b);
      for (i = 0; i < 1000; i++) hits += beat_feed(&b, 2000 + (i * 10 % 125 < 10 ? 6000 : 0) + rand() % 500);
      printf("beats: %d of 80\n", hits); if (hits < 72 || hits > 84) bad++;
      hits = 0; for (i = 0; i < 1000; i++) hits += beat_feed(&b, 3000 + rand() % 300); if (hits > 3) bad++; }
    printf("DSP at 50 MHz for 136x102: %.0f ms on average, %.0f ms at worst\n", sum / (cols * rows), worst);
    if (argc > 1) {
        FILE *o = fopen(argv[1], "wb");
        fprintf(o, "P6 %d %d 255\n", W * cols, H * rows);
        for (i = 0; i < cols * rows * W * H; i++) { fputc(sheet[i] >> 16, o); fputc(sheet[i] >> 8, o); fputc(sheet[i], o); }
        fclose(o);
    }
    free(sheet);
    printf("DSP Fractal's sums: %s\n", bad ? "WRONG" : "ok");
    return bad != 0;
}
