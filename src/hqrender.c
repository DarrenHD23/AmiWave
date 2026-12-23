/*
 * AmiWave - high-quality main window picture (32-bit, antialiased)
 *
 * Three layers: a cached background (gradient, frame), the LED wall drawn
 * every frame, and a cached overlay with the text and the glassy buttons,
 * composited on top so the bars show through the buttons.
 */
#include <stdlib.h>
#include <string.h>
#include "hqrender.h"
#include "rgbgfx.h"

static struct RBuf bg, ov;
static short *ov_x0, *ov_x1;
static int bg_key_w, bg_key_h, bg_key_bl;
static const void *bg_key_theme;
static uint32_t bg_key_corner;
static unsigned long ov_key;
static int ov_valid;
static struct RFont *f_title, *f_artist, *f_status;
static int fpx_title, fpx_artist, fpx_status;
static unsigned char *cellmask;
static int cell_key;

static const rgb_t WHITE = RGB(255, 250, 246);
static const rgb_t BLACK = RGB(6, 4, 14);

static rgb_t mixc(const unsigned char *a, const unsigned char *b, int num, int den)
{
    return RGB(a[0] + (b[0] - a[0]) * num / den, a[1] + (b[1] - a[1]) * num / den,
               a[2] + (b[2] - a[2]) * num / den);
}

static int alloc_buf(struct RBuf *b, int w, int h)
{
    if (b->w == w && b->h == h && b->px) return 1;
    free(b->px);
    b->px = malloc((size_t)w * h * 4);
    b->w = w;
    b->h = h;
    return b->px != NULL;
}

void hq_free(void)
{
    free(bg.px); bg.px = NULL; bg.w = bg.h = 0;
    free(ov.px); ov.px = NULL; ov.w = ov.h = 0;
    free(ov_x0); free(ov_x1); ov_x0 = ov_x1 = NULL;
    free(cellmask); cellmask = NULL;
    rf_close(f_title); rf_close(f_artist); rf_close(f_status);
    f_title = f_artist = f_status = NULL;
    fpx_title = fpx_artist = fpx_status = 0;
    bg_key_w = 0;
    ov_valid = 0;
    cell_key = 0;
}

/* ---- background ------------------------------------------------------ */

static void build_background(const struct HQState *st)
{
    int x, y, w = st->w, h = st->h;
    rgb_t *col = malloc(w * sizeof(rgb_t));
    if (!col) return;
    for (x = 0; x < w; x++) {
        int half = w / 2;
        col[x] = x < half ? mixc(st->bg[0], st->bg[1], x, half ? half : 1)
                          : mixc(st->bg[1], st->bg[2], x - half, w - half);
    }
    for (y = 0; y < h; y++) {
        /* a little darker towards the bottom, like evening sky */
        int shade = 256 - (y * 60) / h;
        uint32_t *p = bg.px + y * w;
        for (x = 0; x < w; x++) {
            rgb_t c = col[x];
            p[x] = 0xff000000UL | ((((c >> 16) & 255) * shade >> 8) << 16)
                 | ((((c >> 8) & 255) * shade >> 8) << 8) | ((c & 255) * shade >> 8);
        }
    }
    free(col);
    /* soft glow behind the right-hand side */
    {
        int k;
        rgb_t gc = RGB(st->bg[2][0], st->bg[2][1], st->bg[2][2]);
        for (k = 1; k <= 8; k++)    /* soft: many faint discs */
            rg_disc(&bg, TOFX(w), TOFX(h / 3), TOFX(h) * k / 10, gc, 9);
    }

    if (st->borderless) {
        /* rounded corners over the screen colour, thin light edge */
        struct RBuf m;
        int r = h / 10;
        m.w = w; m.h = h;
        m.px = malloc((size_t)w * h * 4);
        if (m.px) {
            int i, n = w * h;
            rg_clear(&m, 0xff000000UL | st->corner_rgb);
            /* punch the window shape: draw the background into it */
            for (y = 0; y < h; y++) {
                for (x = 0; x < w; x++) {
                    int inside = 1;
                    int cx = x < r ? r : (x >= w - r ? w - 1 - r : x);
                    int cy = y < r ? r : (y >= h - r ? h - 1 - r : y);
                    if (cx != x && cy != y) {
                        long dx = (x - cx) * FX, dy = (y - cy) * FX;
                        long d2 = dx * dx + dy * dy, rr = (long)r * FX;
                        if (d2 > (rr + FX) * (rr + FX)) inside = 0;
                        else if (d2 > (rr - FX) * (rr - FX)) inside = 2;
                    }
                    if (inside == 1) m.px[y * w + x] = bg.px[y * w + x];
                    else if (inside == 2) m.px[y * w + x] = 0;   /* edge: fixed below */
                }
            }
            /* edge pixels: coverage blend */
            for (y = 0; y < h; y++)
                for (x = 0; x < w; x++)
                    if (m.px[y * w + x] == 0) {
                        int cx = x < r ? r : w - 1 - r, cy = y < r ? r : h - 1 - r;
                        long dx = (x - cx) * FX, dy = (y - cy) * FX, d, cv;
                        unsigned long d2 = dx * dx + dy * dy, s = 0, bit = 1UL << 30;
                        while (bit > d2) bit >>= 2;
                        while (bit) { if (d2 >= s + bit) { d2 -= s + bit; s = (s >> 1) + bit; } else s >>= 1; bit >>= 2; }
                        d = (long)s - (long)r * FX;
                        cv = (FX / 2 - d) * 255 / FX;
                        if (cv < 0) cv = 0;
                        if (cv > 255) cv = 255;
                        {
                            uint32_t a = bg.px[y * w + x], bcol = st->corner_rgb;
                            int k;
                            uint32_t out = 0xff000000UL;
                            for (k = 0; k < 24; k += 8) {
                                long ca = (a >> k) & 255, cb = (bcol >> k) & 255;
                                out |= (uint32_t)((ca * cv + cb * (255 - cv)) / 255) << k;
                            }
                            m.px[y * w + x] = out;
                        }
                    }
            n = w * h;
            for (i = 0; i < n; i++) bg.px[i] = m.px[i];
            free(m.px);
        }
        {
            rgb_t edge = RGB(110, 118, 140);
            int t = FX;
            rg_capsule(&bg, TOFX(r), FX / 2, TOFX(w - r), FX / 2, t / 2, edge, 160);
            rg_capsule(&bg, TOFX(r), TOFX(h) - FX / 2, TOFX(w - r), TOFX(h) - FX / 2, t / 2, edge, 160);
            rg_capsule(&bg, FX / 2, TOFX(r), FX / 2, TOFX(h - r), t / 2, edge, 160);
            rg_capsule(&bg, TOFX(w) - FX / 2, TOFX(r), TOFX(w) - FX / 2, TOFX(h - r), t / 2, edge, 160);
        }
    }
}

/* ---- LED wall ---------------------------------------------------------- */

static void build_cellmask(int cell)
{
    struct RBuf m;
    int i;
    free(cellmask);
    cellmask = malloc(cell * cell);
    m.w = m.h = cell;
    m.px = malloc(cell * cell * 4);
    if (!cellmask || !m.px) { free(m.px); free(cellmask); cellmask = NULL; return; }
    rg_clear(&m, 0);
    rg_rrect(&m, FX / 4, FX / 4, TOFX(cell) - FX / 4, TOFX(cell) - FX / 4, TOFX(cell) / 5, RGB(255, 255, 255), 255);
    for (i = 0; i < cell * cell; i++) cellmask[i] = m.px[i] >> 24;
    free(m.px);
    cell_key = cell;
}

static void led(struct RBuf *b, const struct HQState *st, int col, int row, rgb_t c)
{
    int x0 = st->gx0 + col * st->pitch, y0 = st->gy0 + row * st->pitch, i, j, cell = st->cell;
    if (!cellmask) return;
    for (j = 0; j < cell; j++) {
        int y = y0 + j;
        uint32_t *p;
        if ((unsigned)y >= (unsigned)b->h) continue;
        p = b->px + y * b->w;
        for (i = 0; i < cell; i++) {
            int x = x0 + i, a = cellmask[j * cell + i];
            uint32_t d;
            unsigned ia;
            if ((unsigned)x >= (unsigned)b->w || !a) continue;
            if (a == 255) { p[x] = 0xff000000UL | c; continue; }
            d = p[x];
            ia = 255 - a;
            p[x] = 0xff000000UL
                 | (((((d >> 16) & 255) * ia + ((c >> 16) & 255) * a) / 255) << 16)
                 | (((((d >> 8) & 255) * ia + ((c >> 8) & 255) * a) / 255) << 8)
                 | ((((d & 255) * ia + (c & 255) * a) / 255));
        }
    }
}

static rgb_t row_colour(const struct HQState *st, int row, int col)
{
    /* smooth 5-stop gradient top to bottom, a touch lighter to the right */
    int rows = st->rows > 1 ? st->rows - 1 : 1;
    int pos = row * 4 * 256 / rows, seg = pos >> 8;
    rgb_t c;
    int lift = col * 24 / (st->cols ? st->cols : 1), r, g, b;
    if (seg > 3) seg = 3;
    c = mixc(st->grad[seg], st->grad[seg + 1], pos - seg * 256, 256);
    r = ((c >> 16) & 255) + lift; g = ((c >> 8) & 255) + lift / 2; b = (c & 255) + lift / 3;
    return RGB(r > 255 ? 255 : r, g > 255 ? 255 : g, b > 255 ? 255 : b);
}

static void draw_leds(struct RBuf *b, const struct HQState *st)
{
    int c, r, rows = st->rows;
    if (st->mode == 2) {
        int mid = rows / 2;
        for (c = 0; c < st->cols; c++) {
            long v = st->scope[c * 256 / st->cols];
            int h = (int)(v * (rows / 2) / 26000);
            int a = h < 0 ? mid : mid - h, e = h < 0 ? mid - h : mid;
            if (a < 0) a = 0;
            if (e > rows - 1) e = rows - 1;
            for (r = a; r <= e; r++) led(b, st, c, r, row_colour(st, r, c));
        }
        return;
    }
    for (c = 0; c < st->cols; c++) {
        int lit = st->lit[c], pk = st->peakrow[c];
        if (lit > rows) lit = rows;
        if (st->mode == 1) {
            int mid = rows / 2, half = (lit + 1) / 2;
            for (r = mid - half; r < mid + half; r++)
                if (r >= 0 && r < rows) led(b, st, c, r, row_colour(st, r, c));
        } else {
            for (r = rows - lit; r < rows; r++) led(b, st, c, r, row_colour(st, r, c));
            if (pk > lit && pk <= rows) {
                int x = st->gx0 + c * st->pitch, y = st->gy0 + (rows - pk) * st->pitch;
                int t = st->cell / 3 < 2 ? 2 : st->cell / 3;
                rg_rrect(b, TOFX(x) + FX / 4, TOFX(y), TOFX(x + st->cell) - FX / 4, TOFX(y + t),
                         TOFX(t) / 2, RGB(st->peak[0], st->peak[1], st->peak[2]), 255);
            }
        }
    }
}

/* ---- overlay: text and buttons ------------------------------------------ */

static unsigned long hash_str(unsigned long h, const char *s)
{
    while (s && *s) h = h * 33 + (unsigned char)*s++;
    return h * 33 + 1;
}

static unsigned long overlay_key(const struct HQState *st)
{
    unsigned long h = 5381;
    int i;
    h = hash_str(h, st->title);
    h = hash_str(h, st->artist);
    h = hash_str(h, st->status);
    h = h * 31 + st->w; h = h * 31 + st->h;
    h = h * 31 + st->play_icon; h = h * 31 + st->fav; h = h * 31 + st->mode_icon;
    h = h * 31 + st->artist_is_error; h = h * 31 + st->borderless;
    h = h * 31 + (unsigned long)(size_t)st->grad;
    for (i = 0; i < HQB_N; i++) h = h * 31 + st->btn[i].pressed * 7 + st->btn[i].r;
    return h;
}

static void text_shadowed(struct RFont *f, int x, int y, const char *s, int maxw, rgb_t c, int px)
{
    int o = px / 14 + 1;
    if (!f || !s || !*s) return;
    rf_text(&ov, f, x + o, y + o, s, maxw, BLACK, 110);
    rf_text(&ov, f, x, y, s, maxw, c, 255);
}

/* icon helpers: shapes drawn with a soft shadow below them */
static void tri(int ax, int ay, int bx, int by, int cx, int cy, int sh)
{
    int p[6];
    p[0] = ax + sh; p[1] = ay + sh; p[2] = bx + sh; p[3] = by + sh; p[4] = cx + sh; p[5] = cy + sh;
    rg_poly(&ov, p, 3, BLACK, 90);
    p[0] = ax; p[1] = ay; p[2] = bx; p[3] = by; p[4] = cx; p[5] = cy;
    rg_poly(&ov, p, 3, WHITE, 255);
}

static void bar(int x0, int y0, int x1, int y1, int rad, int sh, rgb_t c)
{
    rg_rrect(&ov, x0 + sh, y0 + sh, x1 + sh, y1 + sh, rad, BLACK, 90);
    rg_rrect(&ov, x0, y0, x1, y1, rad, c, 255);
}

static void build_overlay(const struct HQState *st)
{
    int i, y;
    rgb_t ring = RGB(236, 226, 240);

    memset(ov.px, 0, (size_t)ov.w * ov.h * 4);

    /* fonts follow the window size */
    if (fpx_title != st->title_px) { rf_close(f_title); f_title = rf_open(&font_bold, st->title_px); fpx_title = st->title_px; }
    if (fpx_artist != st->artist_px) { rf_close(f_artist); f_artist = rf_open(&font_book, st->artist_px); fpx_artist = st->artist_px; }
    if (fpx_status != st->status_px) { rf_close(f_status); f_status = rf_open(&font_book, st->status_px); fpx_status = st->status_px; }

    if (f_title) text_shadowed(f_title, st->text_x, st->title_y + rf_ascent(f_title), st->title, st->text_maxw, WHITE, st->title_px);
    if (f_artist) text_shadowed(f_artist, st->text_x, st->artist_y + rf_ascent(f_artist), st->artist, st->artist_maxw,
                                st->artist_is_error ? RGB(255, 170, 70) : WHITE, st->artist_px);
    if (f_status) text_shadowed(f_status, st->text_x, st->status_y + rf_ascent(f_status), st->status, st->status_maxw, WHITE, st->status_px);

    /* transport: glass discs */
    for (i = HQB_PREV; i <= HQB_NEXT; i++) {
        int cx = TOFX(st->btn[i].cx), cy = TOFX(st->btn[i].cy), r = TOFX(st->btn[i].r);
        int s = r / 2, sh = FX + r / 40, t = r / 9;
        int pressed = st->btn[i].pressed;
        rg_disc(&ov, cx, cy, r, RGB(255, 255, 255), pressed ? 70 : 26);
        rg_ring(&ov, cx, cy, r - FX, FX + r / 45, ring, pressed ? 230 : 150);
        if (i == HQB_PREV || i == HQB_NEXT) {
            int dir = i == HQB_NEXT ? 1 : -1;
            int tip = cx + dir * s * 45 / 100, base = cx - dir * s * 55 / 100, bx = cx + dir * s * 62 / 100;
            tri(base, cy - s * 6 / 10, tip, cy, base, cy + s * 6 / 10, sh);
            bar(bx - t, cy - s * 6 / 10, bx + t, cy + s * 6 / 10, t / 2, sh, WHITE);
        } else if (st->play_icon == HQI_PAUSE) {
            int bw = s / 5 + FX;
            bar(cx - s / 2 - bw, cy - s * 6 / 10, cx - s / 2 + bw, cy + s * 6 / 10, bw / 2, sh, WHITE);
            bar(cx + s / 2 - bw, cy - s * 6 / 10, cx + s / 2 + bw, cy + s * 6 / 10, bw / 2, sh, WHITE);
        } else if (st->play_icon == HQI_STOP) {
            bar(cx - s / 2, cy - s / 2, cx + s / 2, cy + s / 2, s / 8, sh, WHITE);
        } else
            tri(cx - s * 4 / 10, cy - s * 7 / 10, cx + s * 7 / 10, cy, cx - s * 4 / 10, cy + s * 7 / 10, sh);
    }

    /* side buttons: dark glass */
    for (i = HQB_STAR; i <= HQB_LIST; i++) {
        int cx = TOFX(st->btn[i].cx), cy = TOFX(st->btn[i].cy), r = TOFX(st->btn[i].r);
        rg_disc(&ov, cx, cy, r, st->btn[i].pressed ? RGB(255, 255, 255) : BLACK, st->btn[i].pressed ? 70 : 60);
        rg_ring(&ov, cx, cy, r - FX / 2, FX, RGB(255, 255, 255), 50);
    }
    {   /* star */
        static const short sx[10] = {0, 265, 951, 428, 588, 0, -588, -428, -951, -265};
        static const short sy[10] = {-1000, -364, -309, 139, 809, 450, 809, 139, -309, -364};
        int cx = TOFX(st->btn[HQB_STAR].cx), cy = TOFX(st->btn[HQB_STAR].cy), R = TOFX(st->btn[HQB_STAR].r) * 7 / 10;
        int p[20];
        rgb_t orange = RGB(255, 158, 30);
        for (i = 0; i < 10; i++) { p[i * 2] = cx + sx[i] * R / 1000; p[i * 2 + 1] = cy + sy[i] * R / 1000 + R / 10; }
        if (st->fav) rg_poly(&ov, p, 10, orange, 255);
        else for (i = 0; i < 10; i++)
            rg_capsule(&ov, p[i * 2], p[i * 2 + 1], p[((i + 1) % 10) * 2], p[((i + 1) % 10) * 2 + 1], FX * 6 / 10 + R / 60, orange, 255);
    }
    {   /* bars: visualiser mode */
        int cx = TOFX(st->btn[HQB_MODE].cx), cy = TOFX(st->btn[HQB_MODE].cy), r = TOFX(st->btn[HQB_MODE].r);
        static const unsigned char hp[3] = {55, 100, 70};
        int bw = r / 9 + FX / 2, gap = r * 4 / 10, hgt = r;
        for (i = 0; i < 3; i++) {
            int x = cx + (i - 1) * gap, hh = hgt * hp[i] / 100;
            if (st->mode_icon == 1) rg_rrect(&ov, x - bw, cy - hh / 2, x + bw, cy + hh / 2, bw, WHITE, 255);
            else if (st->mode_icon == 2) rg_rrect(&ov, x - bw, cy - (i == 1 ? hh / 2 : hh / 6), x + bw, cy + (i == 1 ? hh / 6 : hh / 3), bw, WHITE, 255);
            else rg_rrect(&ov, x - bw, cy + hgt / 2 - hh, x + bw, cy + hgt / 2, bw, WHITE, 255);
        }
    }
    {   /* dots: theme */
        int cx = TOFX(st->btn[HQB_THEME].cx), cy = TOFX(st->btn[HQB_THEME].cy), r = TOFX(st->btn[HQB_THEME].r);
        int d = r / 4;
        rg_disc(&ov, cx - d * 2 - FX, cy, d * 6 / 10, mixc(st->grad[4], st->grad[4], 0, 1), 255);
        rg_disc(&ov, cx, cy, d, mixc(st->grad[2], st->grad[2], 0, 1), 255);
        rg_disc(&ov, cx + d * 2 + FX, cy, d, mixc(st->grad[0], st->grad[0], 0, 1), 255);
    }
    {   /* note: playlist */
        int cx = TOFX(st->btn[HQB_LIST].cx), cy = TOFX(st->btn[HQB_LIST].cy), r = TOFX(st->btn[HQB_LIST].r);
        int u = r / 6;
        int hx = cx - u, hy = cy + u * 2;
        rg_disc(&ov, hx, hy, u + u / 2, WHITE, 255);
        rg_rrect(&ov, hx + u, cy - u * 3, hx + u + u / 2 + FX / 2, hy, FX / 2, WHITE, 255);
        rg_capsule(&ov, hx + u + u / 4, cy - u * 3, hx + u * 3, cy - u, u / 4 + FX / 3, WHITE, 255);
    }
    if (st->borderless) {
        int cx = TOFX(st->btn[HQB_CLOSE].cx), cy = TOFX(st->btn[HQB_CLOSE].cy), r = TOFX(st->btn[HQB_CLOSE].r);
        int k = r / 2, t = r / 10 + FX / 2;
        rg_disc(&ov, cx, cy, r, RGB(255, 255, 255), st->btn[HQB_CLOSE].pressed ? 70 : 18);
        rg_ring(&ov, cx, cy, r - FX, FX + r / 30, ring, 170);
        rg_capsule(&ov, cx - k, cy - k, cx + k, cy + k, t, WHITE, 255);
        rg_capsule(&ov, cx - k, cy + k, cx + k, cy - k, t, WHITE, 255);
        {   /* resize grip */
            int x1 = TOFX(st->w - st->h / 16), y1 = TOFX(st->h - st->h / 16), g = TOFX(st->h / 14);
            for (i = 1; i <= 3; i++)
                rg_capsule(&ov, x1 - g * i / 2, y1, x1, y1 - g * i / 2, FX * 6 / 10, ring, 170);
        }
    }

    /* rows the composite has to look at */
    for (y = 0; y < ov.h; y++) {
        const uint32_t *p = ov.px + y * ov.w;
        int a = 0, b = ov.w - 1;
        while (a < ov.w && !(p[a] >> 24)) a++;
        while (b > a && !(p[b] >> 24)) b--;
        ov_x0[y] = a;
        ov_x1[y] = a < ov.w ? b : -1;
    }
}

int hq_render(const struct HQState *st, uint32_t *px)
{
    struct RBuf out;
    unsigned long key;
    int bl = st->borderless;

    if (!alloc_buf(&bg, st->w, st->h) || !alloc_buf(&ov, st->w, st->h)) { hq_free(); return 0; }
    if (bg_key_w != st->w || bg_key_h != st->h || bg_key_theme != (const void *)st->bg ||
        bg_key_bl != bl || bg_key_corner != st->corner_rgb) {
        build_background(st);
        bg_key_w = st->w; bg_key_h = st->h; bg_key_theme = st->bg; bg_key_bl = bl; bg_key_corner = st->corner_rgb;
        ov_valid = 0;
        free(ov_x0); free(ov_x1);
        ov_x0 = malloc(st->h * sizeof(short));
        ov_x1 = malloc(st->h * sizeof(short));
        if (!ov_x0 || !ov_x1) { hq_free(); return 0; }
    }
    if (cell_key != st->cell) build_cellmask(st->cell);
    key = overlay_key(st);
    if (!ov_valid || key != ov_key) {
        build_overlay(st);
        ov_key = key;
        ov_valid = 1;
    }

    out.px = px; out.w = st->w; out.h = st->h;
    memcpy(px, bg.px, (size_t)st->w * st->h * 4);
    draw_leds(&out, st);
    rg_over(&out, &ov, ov_x0, ov_x1);
    return 1;
}
