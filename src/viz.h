/*
 * AmiWave - the Battery Buddy visualiser styles (portable C, no FPU)
 *
 * A port of Battery Buddy's VizPainter (Viz.kt): 18 styles drawn from 32
 * bands, plus AmiWave's own LED wall (style 0, drawn by the renderers).
 * Drawing goes through a small canvas interface so the same code serves
 * the smooth 32-bit renderer and the classic pen renderer.
 */
#ifndef AW_VIZ_H
#define AW_VIZ_H

#include <stdint.h>

#define VIZ_BANDS   32
#define VIZ_STYLES  19
#define VIZ_FX      16          /* sub-pixel units, as in rgbgfx */

extern const char *const viz_style_names[VIZ_STYLES];

/* coordinates: pixels * VIZ_FX; colours 0xRRGGBB; a = alpha 0..255 */
struct VizCanvas {
    void *ctx;
    void (*rect)(void *ctx, int x0, int y0, int x1, int y1, uint32_t c, int a);
    void (*rrect)(void *ctx, int x0, int y0, int x1, int y1, int rad, uint32_t c, int a);
    void (*disc)(void *ctx, int cx, int cy, int r, uint32_t c, int a);
    void (*ring)(void *ctx, int cx, int cy, int r, int thick, uint32_t c, int a);
    void (*line)(void *ctx, int x0, int y0, int x1, int y1, int thick, uint32_t c, int a);
    void (*poly)(void *ctx, const int *pts, int n, uint32_t c, int a);   /* n <= 72 */
    void (*text)(void *ctx, int x, int y, const char *s, uint32_t c, int a); /* small, may be NULL */
};

struct VizColours {
    const unsigned char (*grad)[3];   /* theme: 5 colours, top (high) to bottom (low) */
    uint32_t cap;                     /* peak caps */
};

struct VizParticle { int x, y, vy, size, cp; };

struct Viz {
    int lv[VIZ_BANDS], pk[VIZ_BANDS];          /* 0..4096 */
    unsigned char hist[30][VIZ_BANDS];
    int nhist;
    int ring_r[16], ring_a[16], nrings;
    struct VizParticle parts[72];
    int nparts;
    int needle_l, needle_r, bass, mid, tre, hit, bass_avg;
    unsigned long now, last_beat;
    unsigned long frame;
    unsigned long rnd;
};

void viz_init(struct Viz *v);

/* once per frame. bands: VIZ_BANDS levels 0..4096 and their peaks
   (already smoothed by vis.c); playing: music is running. */
void viz_step(struct Viz *v, unsigned long now_ms, int playing, const int *bands, const int *peaks);

/* draws style 1..18 into the pixel rectangle x, y, w, h.
   wave: 256 recent samples (for the oscilloscope) */
void viz_draw(struct Viz *v, const struct VizCanvas *cv, int style, int x, int y, int w, int h,
              const struct VizColours *col, const short *wave);

#endif
