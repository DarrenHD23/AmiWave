/*
 * AmiWave - small antialiased 32-bit drawing library (portable C)
 *
 * Pixels are premultiplied 0xAARRGGBB. Coordinates of shapes are in
 * 1/16 pixel units (FX), so edges land between pixels smoothly.
 * Integer maths only: works without an FPU.
 */
#ifndef AW_RGBGFX_H
#define AW_RGBGFX_H

#include <stdint.h>
#include "fontdata.h"

#define FX 16
#define TOFX(v) ((v) * FX)

struct RBuf {
    uint32_t *px;
    int w, h;          /* stride == w */
    int cx0, cy0, cx1, cy1;     /* drawing clip, pixels, cx1/cy1 exclusive; cx1 == 0: none */
};

typedef uint32_t rgb_t;    /* 0x00RRGGBB */
#define RGB(r, g, b) (((rgb_t)(r) << 16) | ((rgb_t)(g) << 8) | (rgb_t)(b))

void rg_clear(struct RBuf *b, uint32_t argb);
void rg_rect(struct RBuf *b, int x0, int y0, int x1, int y1, rgb_t c, int a);     /* pixels, inclusive */
void rg_disc(struct RBuf *b, int cx, int cy, int r, rgb_t c, int a);
void rg_ring(struct RBuf *b, int cx, int cy, int r, int thick, rgb_t c, int a);
void rg_capsule(struct RBuf *b, int x0, int y0, int x1, int y1, int rad, rgb_t c, int a);
void rg_rrect(struct RBuf *b, int x0, int y0, int x1, int y1, int rad, rgb_t c, int a);
void rg_poly(struct RBuf *b, const int *pts, int n, rgb_t c, int a);

/* the composite of a premultiplied overlay over an opaque buffer */
/* the same, only inside the rectangle rx0..rx1-1, ry0..ry1-1 */
void rg_over_rect(struct RBuf *dst, const struct RBuf *src, const short *row_x0, const short *row_x1,
                  int rx0, int ry0, int rx1, int ry1);
void rg_over(struct RBuf *dst, const struct RBuf *src, const short *row_x0, const short *row_x1);

/* text: a font at a pixel size (the em height) */
struct RFont;
struct RFont *rf_open(const struct FontData *fd, int px);
void rf_close(struct RFont *f);
int  rf_ascent(struct RFont *f);
int  rf_height(struct RFont *f);
int  rf_width(struct RFont *f, const char *s);
/* draws at pen x, baseline y (pixels); stops before maxw, adding "..." */
void rf_text(struct RBuf *b, struct RFont *f, int x, int y, const char *s, int maxw, rgb_t c, int a);

#endif
