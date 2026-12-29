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
static unsigned long ov_key, ov_status_key;
static long ov_pb_key, ov_vol_key;          /* what the seek bar and the volume showed */
static int band_parts;                      /* which of them changed: 1 text, 2 seek bar, 4 volume */
static int ov_valid;
static unsigned long ov_text_key;   /* the status text the overlay holds */
static struct RFont *f_title, *f_artist, *f_status;
static struct RFont *f_perf, *f_vol;
static int fpx_perf, fpx_vol;
static unsigned long perf_key;
static int title_off = -1;                  /* where the sliding title was last drawn */
static int fpx_title, fpx_artist, fpx_status;
static unsigned char *cellmask;
static int cell_key;
static struct RFont *f_small_viz;
static int fpx_viz;
static int last_pb_pos = -100;
static short *cm_s0, *cm_s1;      /* per cell-mask row: the fully opaque span */
/* the LEDs' peak cap, drawn once (its rounded box) and blended from then on:
   cap_w x cap_h, from (-1, -1) of the cell */
static unsigned char *capmask;
static int cap_key, cap_w, cap_h;
/* every lit LED as it looks on its bit of background (each cell has one
   colour: row_colour()), made the first time it lights, then copied */
#define LC_MAX (3L << 20)
static uint32_t *litcache;
static unsigned char *litvalid;
static int lc_cols, lc_rows, lc_pitch, lc_cell, lc_gx0, lc_gy0, lc_w, lc_h;
static const void *lc_grad;
static unsigned char *cstate;     /* what each LED cell showed last time */
static uint32_t *th_prev, *th_cur;          /* per visualiser tile: the hash of what's drawn on it */
static unsigned char *tdirty;
static int tl_w, tl_h, tl_x0, tl_y0, tl_x1, tl_y1, tl_valid;
static int cs_cols, cs_rows, cs_pitch, cs_cell, cs_gx0, cs_gy0, cs_mode, cs_valid;
static const void *cs_grad, *cs_peak;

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
    last_pb_pos = -100;
    free(bg.px); bg.px = NULL; bg.w = bg.h = 0;
    free(ov.px); ov.px = NULL; ov.w = ov.h = 0;
    free(ov_x0); free(ov_x1); ov_x0 = ov_x1 = NULL;
    free(cellmask); cellmask = NULL;
    free(capmask); capmask = NULL; cap_key = 0;
    free(litcache); free(litvalid); litcache = NULL; litvalid = NULL; lc_cols = 0;
    free(cm_s0); free(cm_s1); cm_s0 = cm_s1 = NULL;
    free(cstate); cstate = NULL; cs_valid = 0;
    free(th_prev); free(th_cur); free(tdirty); th_prev = th_cur = NULL; tdirty = NULL; tl_valid = 0;
    rf_close(f_title); rf_close(f_artist); rf_close(f_status);
    rf_close(f_perf); f_perf = NULL; fpx_perf = 0; perf_key = 0; title_off = -1;
    rf_close(f_vol); f_vol = NULL; fpx_vol = 0;
    rf_close(f_small_viz); f_small_viz = NULL; fpx_viz = 0;
    f_title = f_artist = f_status = NULL;
    fpx_title = fpx_artist = fpx_status = 0;
    bg_key_w = 0;
    ov_valid = 0;
    cell_key = 0;
}

/* ---- background ------------------------------------------------------ */

static void build_background(const struct HQState *st)
{
    lc_cols = 0;            /* the lit-LED cache shows the old background */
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
        /* square window with a raised 3D bevel */
        int bw = h / 70 < 2 ? 2 : h / 70, i;
        for (i = 0; i < bw; i++) {
            int la = 200 - i * 150 / bw, da = 230 - i * 150 / bw;
            rg_rect(&bg, i, i, w - 1 - i, i, RGB(255, 255, 255), la);           /* top    */
            rg_rect(&bg, i, i + 1, i, h - 1 - i, RGB(255, 255, 255), la * 3 / 4); /* left */
            rg_rect(&bg, i + 1, h - 1 - i, w - 1 - i, h - 1 - i, BLACK, da);    /* bottom */
            rg_rect(&bg, w - 1 - i, i + 1, w - 1 - i, h - 2 - i, BLACK, da * 4 / 5); /* right */
        }
        /* a fine dark groove inside the bevel */
        rg_rect(&bg, bw, bw, w - 1 - bw, bw, BLACK, 90);
        rg_rect(&bg, bw, bw, bw, h - 1 - bw, BLACK, 90);
        rg_rect(&bg, bw, h - 1 - bw, w - 1 - bw, h - 1 - bw, RGB(255, 255, 255), 40);
        rg_rect(&bg, w - 1 - bw, bw, w - 1 - bw, h - 1 - bw, RGB(255, 255, 255), 40);
    }
}

/* ---- LED wall ---------------------------------------------------------- */

static void build_cellmask(int cell)
{
    struct RBuf m;
    int i, j;
    memset(&m, 0, sizeof(m));
    free(cellmask); free(cm_s0); free(cm_s1);
    cellmask = malloc(cell * cell);
    cm_s0 = malloc(cell * sizeof(short));
    cm_s1 = malloc(cell * sizeof(short));
    m.w = m.h = cell;
    m.px = malloc(cell * cell * 4);
    if (!cellmask || !m.px || !cm_s0 || !cm_s1) {
        free(m.px); free(cellmask); free(cm_s0); free(cm_s1);
        cellmask = NULL; cm_s0 = cm_s1 = NULL;
        return;
    }
    rg_clear(&m, 0);
    rg_rrect(&m, FX / 4, FX / 4, TOFX(cell) - FX / 4, TOFX(cell) - FX / 4, TOFX(cell) / 5, RGB(255, 255, 255), 255);
    for (i = 0; i < cell * cell; i++) cellmask[i] = m.px[i] >> 24;
    for (j = 0; j < cell; j++) {
        const unsigned char *r = cellmask + j * cell;
        int a = 0, e = cell;
        while (a < cell && r[a] != 255) a++;
        while (e > a && r[e - 1] != 255) e--;
        /* the middle must really be all opaque */
        for (i = a; i < e; i++) if (r[i] != 255) { a = e = 0; break; }
        cm_s0[j] = a;
        cm_s1[j] = e;
    }
    free(m.px);
    cell_key = cell;
}

/* draws one LED, writing every pixel of its box: the corners are blended
   with the background buffer, not with what is there now, so a cell can
   be redrawn on its own without first restoring the area. c == NO_LED
   restores the box to the background. */
#define NO_LED 0xffffffffUL

static void blend_run(uint32_t *p, const uint32_t *g, const unsigned char *m, int a0, int a1,
                      unsigned cr, unsigned cg, unsigned cb, uint32_t solid)
{
    int i;
    for (i = a0; i < a1; i++) {
        unsigned a = m[i], ia;
        uint32_t d;
        if (a == 255) { p[i] = solid; continue; }
        d = g[i];
        if (!a) { p[i] = d; continue; }
        a += a >> 7;
        ia = 256 - a;
        p[i] = 0xff000000UL
             | (((((d >> 16) & 255) * ia + cr * a) >> 8) << 16)
             | (((((d >> 8) & 255) * ia + cg * a) >> 8) << 8)
             | ((((d & 255) * ia + cb * a) >> 8));
    }
}

static void led(struct RBuf *b, const struct HQState *st, int col, int row, rgb_t c)
{
    int x0 = st->gx0 + col * st->pitch, y0 = st->gy0 + row * st->pitch, j, cell = st->cell;
    int xa = 0, xb = cell;
    unsigned cr = (c >> 16) & 255, cg = (c >> 8) & 255, cb = c & 255;
    uint32_t solid = 0xff000000UL | c;
    if (!cellmask) return;
    if (x0 < 0) xa = -x0;
    if (x0 + xb > b->w) xb = b->w - x0;
    if (xb <= xa) return;
    for (j = 0; j < cell; j++) {
        int y = y0 + j, s0, s1;
        uint32_t *p;
        const uint32_t *g;
        const unsigned char *m = cellmask + j * cell;
        if ((unsigned)y >= (unsigned)b->h) continue;
        p = b->px + y * b->w + x0;
        g = bg.px + y * bg.w + x0;
        if (c == NO_LED) {
            memcpy(p + xa, g + xa, (size_t)(xb - xa) * 4);
            continue;
        }
        s0 = cm_s0[j] < xa ? xa : cm_s0[j];
        s1 = cm_s1[j] > xb ? xb : cm_s1[j];
        if (s1 <= s0) { blend_run(p, g, m, xa, xb, cr, cg, cb, solid); continue; }
        blend_run(p, g, m, xa, s0, cr, cg, cb, solid);
        {   /* the opaque middle: a plain fill */
            uint32_t *q = p + s0, *e = p + s1;
            while (q + 4 <= e) { q[0] = solid; q[1] = solid; q[2] = solid; q[3] = solid; q += 4; }
            while (q < e) *q++ = solid;
        }
        blend_run(p, g, m, s1, xb, cr, cg, cb, solid);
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

/* The LED wall remembers what every cell showed (0 dark, 1 lit, 2 dark
   with the peak cap) and redraws only the cells that change. */

static void cell_states(const struct HQState *st, unsigned char *ns)
{
    int c, r, rows = st->rows;
    for (c = 0; c < st->cols; c++) {
        unsigned char *col = ns + c * rows;
        int a = rows, e = rows - 1, cap = -1;      /* lit rows a..e */
        if (st->mode == 2) {
            long v = st->scope[c * 256 / st->cols];
            int mid = rows / 2, h = (int)(v * (rows / 2) / 26000);
            a = h < 0 ? mid : mid - h; e = h < 0 ? mid - h : mid;
            if (a < 0) a = 0;
            if (e > rows - 1) e = rows - 1;
        } else {
            int lit = st->lit[c], pk = st->peakrow[c];
            if (lit > rows) lit = rows;
            if (lit < 0) lit = 0;
            if (st->mode == 1) {
                int mid = rows / 2, half = (lit + 1) / 2;
                a = mid - half; e = mid + half - 1;
            } else {
                a = rows - lit;
                if (pk > lit && pk <= rows) cap = rows - pk;
            }
        }
        for (r = 0; r < rows; r++) col[r] = (r >= a && r <= e) ? 1 : r == cap ? 2 : 0;
    }
}

static void build_capmask(int cell)
{
    struct RBuf m;
    int t = cell / 3 < 2 ? 2 : cell / 3, i;
    free(capmask);
    cap_w = cell + 2; cap_h = t + 3;
    capmask = malloc(cap_w * cap_h);
    memset(&m, 0, sizeof(m));
    m.w = cap_w; m.h = cap_h;
    m.px = malloc(cap_w * cap_h * 4);
    if (!capmask || !m.px) { free(capmask); free(m.px); capmask = NULL; cap_key = 0; return; }
    rg_clear(&m, 0);
    /* the same rounded box draw_cell used to draw for every cap */
    rg_rrect(&m, TOFX(1) + FX / 4, TOFX(1), TOFX(1 + cell) - FX / 4, TOFX(1 + t),
             TOFX(t) / 2, RGB(255, 255, 255), 255);
    for (i = 0; i < cap_w * cap_h; i++) capmask[i] = m.px[i] >> 24;
    free(m.px);
    cap_key = cell;
}

static void lit_cell(struct RBuf *b, const struct HQState *st, int c, int r)
{
    int x0 = st->gx0 + c * st->pitch, y0 = st->gy0 + r * st->pitch, cell = st->cell, j;
    long n = (long)st->cols * st->rows;
    uint32_t *cp;
    if (lc_cols != st->cols || lc_rows != st->rows || lc_pitch != st->pitch || lc_cell != cell ||
        lc_gx0 != st->gx0 || lc_gy0 != st->gy0 || lc_w != b->w || lc_h != b->h || lc_grad != (const void *)st->grad) {
        free(litcache); free(litvalid); litcache = NULL; litvalid = NULL;
        if (n * cell * cell * 4 <= LC_MAX) {
            litcache = malloc((size_t)(n * cell * cell * 4));
            litvalid = calloc((size_t)n, 1);
            if (!litcache || !litvalid) { free(litcache); free(litvalid); litcache = NULL; litvalid = NULL; }
        }
        lc_cols = st->cols; lc_rows = st->rows; lc_pitch = st->pitch; lc_cell = cell;
        lc_gx0 = st->gx0; lc_gy0 = st->gy0; lc_w = b->w; lc_h = b->h; lc_grad = st->grad;
    }
    /* cells cut by the buffer's edge are drawn every time */
    if (!litcache || x0 < 0 || y0 < 0 || x0 + cell > b->w || y0 + cell > b->h) {
        led(b, st, c, r, row_colour(st, r, c));
        return;
    }
    cp = litcache + ((long)c * st->rows + r) * cell * cell;
    if (!litvalid[c * st->rows + r]) {
        led(b, st, c, r, row_colour(st, r, c));
        for (j = 0; j < cell; j++) memcpy(cp + j * cell, b->px + (y0 + j) * b->w + x0, (size_t)cell * 4);
        litvalid[c * st->rows + r] = 1;
        return;
    }
    for (j = 0; j < cell; j++) memcpy(b->px + (y0 + j) * b->w + x0, cp + j * cell, (size_t)cell * 4);
}

/* set while only changed cells are drawn: each one then gets the overlay
   (text over the wall, "Paused") composited on it, since a cell is drawn
   whole from the background; the gaps between cells keep theirs */
static int led_compose;
static void draw_cell2(struct RBuf *b, const struct HQState *st, int c, int r, int s);

static void draw_cell(struct RBuf *b, const struct HQState *st, int c, int r, int s)
{
    draw_cell2(b, st, c, r, s);
    if (led_compose) {
        int x = st->gx0 + c * st->pitch, y = st->gy0 + r * st->pitch;
        rg_over_rect(b, &ov, ov_x0, ov_x1, x, y, x + st->cell, y + st->cell);
    }
}

static void draw_cell2(struct RBuf *b, const struct HQState *st, int c, int r, int s)
{
    if (s == 1) { lit_cell(b, st, c, r); return; }
    led(b, st, c, r, NO_LED);
    if (s == 2) {
        int x = st->gx0 + c * st->pitch - 1, y = st->gy0 + r * st->pitch - 1, j, xa = 0, xb;
        rgb_t pc = RGB(st->peak[0], st->peak[1], st->peak[2]);
        if (cap_key != st->cell) build_capmask(st->cell);
        if (!capmask) return;
        xb = cap_w;
        if (x < 0) xa = -x;
        if (x + xb > b->w) xb = b->w - x;
        if (xb <= xa) return;
        for (j = 0; j < cap_h; j++) {
            int yy = y + j;
            uint32_t *p;
            if ((unsigned)yy >= (unsigned)b->h) continue;
            p = b->px + yy * b->w + x;
            /* over what is there (the cell was just restored, the gaps are
               always the background) */
            blend_run(p, p, capmask + j * cap_w, xa, xb, (pc >> 16) & 255, (pc >> 8) & 255, pc & 255,
                      0xff000000UL | pc);
        }
    }
}

/* draws the cells; with only_changed, just those that differ from last
   time, and lists their rectangles in st->rects. Returns 0 when there are
   too many rectangles to list (then the caller sends the whole area). */
static int draw_leds(struct RBuf *b, struct HQState *st, int only_changed)
{
    int c, r, rows = st->rows, n = st->cols * rows, listed = 1;
    unsigned char *ns;
    if (rows <= 0 || st->cols <= 0) return 1;
    if (!cstate || cs_cols * cs_rows != n || cs_rows != rows) {
        free(cstate);
        cstate = malloc((size_t)n);
        cs_valid = 0;
    }
    if (!cstate) only_changed = 0;
    if (cs_cols != st->cols || cs_rows != rows || cs_pitch != st->pitch || cs_cell != st->cell ||
        cs_gx0 != st->gx0 || cs_gy0 != st->gy0 || cs_mode != st->mode ||
        cs_grad != (const void *)st->grad || cs_peak != (const void *)st->peak)
        cs_valid = 0;
    if (!cs_valid) only_changed = 0;
    ns = malloc((size_t)n);
    if (!ns) {          /* draw it all the old way */
        if (cstate) cs_valid = 0;
        return 0;
    }
    cell_states(st, ns);
    st->nrects = 0;
    for (c = 0; c < st->cols; c++) {
        int lo = rows, hi = -1;
        for (r = 0; r < rows; r++) {
            int s = ns[c * rows + r];
            if (only_changed && cstate[c * rows + r] == s) continue;
            draw_cell(b, st, c, r, s);
            if (r < lo) lo = r;
            hi = r;
        }
        if (only_changed && hi >= 0 && listed) {
            int x = st->gx0 + c * st->pitch, y = st->gy0 + lo * st->pitch;
            int w = st->cell, h = (hi - lo) * st->pitch + st->cell;
            int k = st->nrects - 1;
            /* join it to the previous column's rectangle when little is wasted */
            if (k >= 0 && st->rects[k].x + st->rects[k].w + (st->pitch - st->cell) == x) {
                int ux0 = st->rects[k].x, uy0 = st->rects[k].y < y ? st->rects[k].y : y;
                int uy1 = st->rects[k].y + st->rects[k].h > y + h ? st->rects[k].y + st->rects[k].h : y + h;
                long ua = (long)(x + w - ux0) * (uy1 - uy0);
                long sa = (long)st->rects[k].w * st->rects[k].h + (long)w * h;
                if (ua * 2 <= sa * 3) {
                    st->rects[k].y = uy0; st->rects[k].w = x + w - ux0; st->rects[k].h = uy1 - uy0;
                    continue;
                }
            }
            if (st->nrects >= HQ_MAX_RECTS) { listed = 0; st->nrects = 0; continue; }
            st->rects[st->nrects].x = x; st->rects[st->nrects].y = y;
            st->rects[st->nrects].w = w; st->rects[st->nrects].h = h;
            st->nrects++;
        }
    }
    if (cstate) {
        memcpy(cstate, ns, (size_t)n);
        cs_valid = 1;
        cs_cols = st->cols; cs_rows = rows; cs_pitch = st->pitch; cs_cell = st->cell;
        cs_gx0 = st->gx0; cs_gy0 = st->gy0; cs_mode = st->mode;
        cs_grad = st->grad; cs_peak = st->peak;
    }
    free(ns);
    return listed;
}

/* ---- Battery Buddy styles through the canvas ----------------------------- */

/* ---- which parts of the visualiser a frame changes ----
   The visualiser area is cut into TILE x TILE tiles. A frame first runs the
   style without drawing: every shape adds what it puts into each tile under
   it to that tile's hash (only what can change the tile's pixels: a bar's
   far end, beyond the tile, is left out). Tiles whose hash is the same as
   last frame's look the same, so only the others are restored, drawn (each
   shape clipped to them) and sent. The lower parts of bars, unlit LEDs and
   meter scales cost nothing while they stay the same. */
#define TILE 16
enum { OP_RRECT, OP_DISC, OP_RING, OP_LINE, OP_POLY, OP_TEXT };
struct Op { int kind, x0, y0, x1, y1, r, t, a, n; uint32_t col; const int *pts; const char *s; };

static int cv_pass;                         /* 0 draw everything, 1 hash, 2 draw the changed tiles */

static uint32_t mix(uint32_t h, uint32_t v)
{
    h ^= v;
    h *= 0x01000193UL;
    return h ^ (h >> 15);
}

static void op_draw(struct RBuf *b, const struct Op *o)
{
    switch (o->kind) {
    case OP_RRECT: rg_rrect(b, o->x0, o->y0, o->x1, o->y1, o->r, o->col, o->a); break;
    case OP_DISC:  rg_disc(b, o->x0, o->y0, o->r, o->col, o->a); break;
    case OP_RING:  rg_ring(b, o->x0, o->y0, o->r, o->t, o->col, o->a); break;
    case OP_LINE:  rg_capsule(b, o->x0, o->y0, o->x1, o->y1, o->r, o->col, o->a); break;
    case OP_POLY:  rg_poly(b, o->pts, o->n, o->col, o->a); break;
    case OP_TEXT:
        if (f_small_viz)
            rf_text(b, f_small_viz, o->x0 / FX, o->y0 / FX + rf_ascent(f_small_viz) / 2, o->s, 400, o->col, o->a);
        break;
    }
}

/* bx0..by1: the shape's bounds in pixels, inclusive */
static void cv_do(void *c, const struct Op *o, int bx0, int by0, int bx1, int by1)
{
    struct RBuf *b = (struct RBuf *)c;
    int tx0, ty0, tx1, ty1, tx, ty;
    if (cv_pass == 0) { op_draw(b, o); return; }
    bx0 -= 2; by0 -= 2; bx1 += 2; by1 += 2;             /* antialiased edges */
    if (bx1 < tl_x0 || by1 < tl_y0 || bx0 >= tl_x1 || by0 >= tl_y1) return;
    tx0 = bx0 < tl_x0 ? 0 : (bx0 - tl_x0) / TILE;
    ty0 = by0 < tl_y0 ? 0 : (by0 - tl_y0) / TILE;
    tx1 = (bx1 - tl_x0) / TILE; ty1 = (by1 - tl_y0) / TILE;
    if (tx1 >= tl_w) tx1 = tl_w - 1;
    if (ty1 >= tl_h) ty1 = tl_h - 1;

    if (cv_pass == 1) {
        uint32_t base = mix(mix(mix(0x9e3779b9UL, (uint32_t)o->kind), o->col), (uint32_t)o->a);
        long e0 = 0, e1 = 0, f0 = 0, f1 = 0, rin2 = 0;
        int convex = 0;
        if (o->kind == OP_RRECT) {
            /* the inner edges, as rg_rrect works them out */
            long cx = (o->x0 + o->x1) / 2, cy = (o->y0 + o->y1) / 2;
            long hx = (o->x1 - o->x0) / 2 - o->r, hy = (o->y1 - o->y0) / 2 - o->r;
            if (hx < 0) hx = 0;
            if (hy < 0) hy = 0;
            e0 = cx - hx; e1 = cx + hx; f0 = cy - hy; f1 = cy + hy;
            base = mix(base, (uint32_t)o->r);
        } else if (o->kind == OP_DISC) {
            long rin = o->r > FX ? o->r - FX : 0;
            rin2 = rin * rin;
            base = mix(mix(mix(base, (uint32_t)o->x0), (uint32_t)o->y0), (uint32_t)o->r);
        } else if (o->kind == OP_POLY) {
            int i, pos = 0, neg = 0;
            for (i = 0; i < o->n * 2; i++) base = mix(base, (uint32_t)o->pts[i]);
            /* convex? then tiles wholly inside it are plain colour */
            for (i = 0; i < o->n; i++) {
                const int *p0 = o->pts + i * 2, *p1 = o->pts + ((i + 1) % o->n) * 2, *p2 = o->pts + ((i + 2) % o->n) * 2;
                long cr = (long)(p1[0] - p0[0]) * (p2[1] - p1[1]) - (long)(p1[1] - p0[1]) * (p2[0] - p1[0]);
                if (cr > 0) pos = 1;
                if (cr < 0) neg = 1;
            }
            convex = pos ^ neg ? (pos ? 1 : -1) : 0;
        } else {
            const char *q;
            base = mix(mix(mix(mix(mix(base, (uint32_t)o->x0), (uint32_t)o->y0), (uint32_t)o->x1), (uint32_t)o->y1), (uint32_t)(o->r * 977 + o->t));
            if (o->s) for (q = o->s; *q; q++) base = mix(base, (unsigned char)*q);
        }
        for (ty = ty0; ty <= ty1; ty++) {
            long py0 = (long)(tl_y0 + ty * TILE), py1 = py0 + TILE;
            if (py1 > tl_y1) py1 = tl_y1;
            for (tx = tx0; tx <= tx1; tx++) {
                long px0 = (long)(tl_x0 + tx * TILE), px1 = px0 + TILE;
                uint32_t h = base;
                if (px1 > tl_x1) px1 = tl_x1;
                if (o->kind == OP_RRECT) {
                    /* an edge more than 2 pixels beyond the tile on the
                       outer side only makes its pixels fully covered */
                    long wx0 = px0 * FX - 2 * FX, wx1 = px1 * FX + 2 * FX;
                    long wy0 = py0 * FX - 2 * FX, wy1 = py1 * FX + 2 * FX;
                    h = mix(mix(mix(mix(h, (uint32_t)(e0 < wx0 ? wx0 : e0)), (uint32_t)(e1 > wx1 ? wx1 : e1)),
                                (uint32_t)(f0 < wy0 ? wy0 : f0)), (uint32_t)(f1 > wy1 ? wy1 : f1));
                } else if (o->kind == OP_DISC && rin2) {
                    /* a tile wholly inside the disc is plain colour */
                    long ax = px0 * FX + FX / 2 - o->x0, bxx = (px1 - 1) * FX + FX / 2 - o->x0;
                    long ay = py0 * FX + FX / 2 - o->y0, byy = (py1 - 1) * FX + FX / 2 - o->y0;
                    long mx = ax * ax > bxx * bxx ? ax * ax : bxx * bxx, my = ay * ay > byy * byy ? ay * ay : byy * byy;
                    if (mx + my < rin2) h = mix(base, 0x51ed270bUL) ^ o->col;
                } else if (o->kind == OP_POLY && convex) {
                    /* the tile and a pixel around it inside every edge */
                    long cxs[4], cys[4];
                    int i, c, in = 1;
                    cxs[0] = cxs[3] = px0 * FX - FX; cxs[1] = cxs[2] = px1 * FX + FX;
                    cys[0] = cys[1] = py0 * FX - FX; cys[2] = cys[3] = py1 * FX + FX;
                    for (i = 0; i < o->n && in; i++) {
                        const int *p0 = o->pts + i * 2, *p1 = o->pts + ((i + 1) % o->n) * 2;
                        if (p0[0] == p1[0] && p0[1] == p1[1]) continue;
                        for (c = 0; c < 4; c++) {
                            long cr = (long)(p1[0] - p0[0]) * (cys[c] - p0[1]) - (long)(p1[1] - p0[1]) * (cxs[c] - p0[0]);
                            if (cr * convex <= 0) { in = 0; break; }
                        }
                    }
                    if (in) h = mix(mix(mix(0x9e3779b9UL, 0x2545f491UL), o->col), (uint32_t)o->a);
                }
                th_cur[ty * tl_w + tx] = mix(th_cur[ty * tl_w + tx], h);
            }
        }
        return;
    }

    /* pass 2: draw into the changed tiles only, rows with the same pattern together */
    for (ty = ty0; ty <= ty1;) {
        const unsigned char *seg = tdirty + ty * tl_w + tx0;
        int len = tx1 - tx0 + 1, te = ty, k;
        for (k = 0; k < len && !seg[k]; k++) ;
        if (k == len) { ty++; continue; }       /* nothing changed in this row */
        while (te + 1 <= ty1) {                 /* rows below with the same pattern */
            const unsigned char *nx = tdirty + (te + 1) * tl_w + tx0;
            int q;
            for (q = 0; q < len && nx[q] == seg[q]; q++) ;
            if (q < len) break;
            te++;
        }
        for (k = 0; k < len; k++) {
            int ke = k;
            if (!seg[k]) continue;
            while (ke + 1 < len && seg[ke + 1]) ke++;
            b->cx0 = tl_x0 + (tx0 + k) * TILE;
            b->cx1 = tl_x0 + (tx0 + ke + 1) * TILE;
            b->cy0 = tl_y0 + ty * TILE;
            b->cy1 = tl_y0 + (te + 1) * TILE;
            if (b->cx1 > tl_x1) b->cx1 = tl_x1;
            if (b->cy1 > tl_y1) b->cy1 = tl_y1;
            if (b->cx0 < 0) b->cx0 = 0;
            if (b->cy0 < 0) b->cy0 = 0;
            if (b->cx1 > b->w) b->cx1 = b->w;
            if (b->cy1 > b->h) b->cy1 = b->h;
            if (b->cx1 > b->cx0 && b->cy1 > b->cy0) op_draw(b, o);
            k = ke;
        }
        b->cx0 = b->cy0 = b->cx1 = b->cy1 = 0;
        ty = te + 1;
    }
}
#define TLF(v) ((v) / FX)

static void cv_rect(void *c, int x0, int y0, int x1, int y1, uint32_t col, int a)
{
    struct Op o; o.kind = OP_RRECT; o.x0 = x0; o.y0 = y0; o.x1 = x1; o.y1 = y1; o.r = 0; o.col = col; o.a = a;
    cv_do(c, &o, TLF(x0), TLF(y0), TLF(x1), TLF(y1));
}
static void cv_rrect(void *c, int x0, int y0, int x1, int y1, int r, uint32_t col, int a)
{
    struct Op o; o.kind = OP_RRECT; o.x0 = x0; o.y0 = y0; o.x1 = x1; o.y1 = y1; o.r = r; o.col = col; o.a = a;
    cv_do(c, &o, TLF(x0), TLF(y0), TLF(x1), TLF(y1));
}
static void cv_disc(void *c, int x, int y, int r, uint32_t col, int a)
{
    struct Op o; o.kind = OP_DISC; o.x0 = x; o.y0 = y; o.r = r; o.col = col; o.a = a;
    cv_do(c, &o, TLF(x - r), TLF(y - r), TLF(x + r), TLF(y + r));
}
static void cv_ring(void *c, int x, int y, int r, int t, uint32_t col, int a)
{
    struct Op o; o.kind = OP_RING; o.x0 = x; o.y0 = y; o.x1 = o.y1 = 0; o.r = r; o.t = t; o.col = col; o.a = a; o.s = NULL;
    cv_do(c, &o, TLF(x - r - t), TLF(y - r - t), TLF(x + r + t), TLF(y + r + t));
}
static void cv_line(void *c, int x0, int y0, int x1, int y1, int t, uint32_t col, int a)
{
    struct Op o;
    int rad = t / 2 < FX / 2 ? FX / 2 : t / 2;
    o.kind = OP_LINE; o.x0 = x0; o.y0 = y0; o.x1 = x1; o.y1 = y1; o.r = rad; o.t = 0; o.col = col; o.a = a; o.s = NULL;
    cv_do(c, &o, TLF((x0 < x1 ? x0 : x1) - rad), TLF((y0 < y1 ? y0 : y1) - rad),
          TLF((x0 > x1 ? x0 : x1) + rad), TLF((y0 > y1 ? y0 : y1) + rad));
}
static void cv_poly(void *c, const int *p, int n, uint32_t col, int a)
{
    struct Op o;
    int i, x0 = p[0], y0 = p[1], x1 = p[0], y1 = p[1];
    for (i = 1; i < n; i++) {
        if (p[i * 2] < x0) x0 = p[i * 2];
        if (p[i * 2] > x1) x1 = p[i * 2];
        if (p[i * 2 + 1] < y0) y0 = p[i * 2 + 1];
        if (p[i * 2 + 1] > y1) y1 = p[i * 2 + 1];
    }
    o.kind = OP_POLY; o.pts = p; o.n = n; o.col = col; o.a = a;
    cv_do(c, &o, TLF(x0), TLF(y0), TLF(x1), TLF(y1));
}
static void cv_text(void *c, int x, int y, const char *s, uint32_t col, int a)
{
    struct Op o;
    int px = fpx_viz;
    if (!f_small_viz) return;
    o.kind = OP_TEXT; o.x0 = x; o.y0 = y; o.x1 = o.y1 = 0; o.r = o.t = 0; o.s = s; o.col = col; o.a = a;
    cv_do(c, &o, TLF(x) - 2, TLF(y) - px, TLF(x) + rf_width(f_small_viz, s) + 2, TLF(y) + px);
}

static void draw_viz(struct RBuf *b, const struct HQState *st)
{
    struct VizCanvas cv;
    struct VizColours vc;
    int px = st->vh / 9 < 8 ? 8 : st->vh / 9;
    if (fpx_viz != px) { rf_close(f_small_viz); f_small_viz = rf_open(&font_bold, px); fpx_viz = px; }
    cv.ctx = b; cv.rect = cv_rect; cv.rrect = cv_rrect; cv.disc = cv_disc; cv.ring = cv_ring;
    cv.line = cv_line; cv.poly = cv_poly; cv.text = cv_text;
    vc.grad = st->grad;
    vc.cap = RGB(st->peak[0], st->peak[1], st->peak[2]);
    if (cv_pass == 0) {
        /* keep the shapes inside the visualiser, as the tile path does, so
           nothing is left behind outside it (rings, particles) */
        b->cx0 = st->vx < 0 ? 0 : st->vx; b->cy0 = st->vy < 0 ? 0 : st->vy;
        b->cx1 = st->vx + st->vw > b->w ? b->w : st->vx + st->vw;
        b->cy1 = st->vy + st->vh > b->h ? b->h : st->vy + st->vh;
        if (b->cx1 <= b->cx0 || b->cy1 <= b->cy0) { b->cx0 = b->cy0 = b->cx1 = b->cy1 = 0; return; }
    }
    viz_draw(st->viz, &cv, st->viz_style, st->vx, st->vy, st->vw, st->vh, &vc, st->scope);
    if (cv_pass == 0) b->cx0 = b->cy0 = b->cx1 = b->cy1 = 0;
}

static void draw_progress(struct RBuf *b, const struct HQState *st)
{
    int x0 = TOFX(st->pb_x0), x1 = TOFX(st->pb_x1), y = TOFX(st->pb_y), t = TOFX(st->pb_t);
    if (st->pb_pos == -1 || x1 <= x0) return;
    rg_rrect(b, x0, y - t / 2 + FX, x1, y + t / 2 + FX, t / 2, BLACK, 80);             /* groove shadow */
    rg_rrect(b, x0, y - t / 2, x1, y + t / 2, t / 2, RGB(255, 255, 255), st->pb_pos == -2 ? 22 : 45);
    if (st->pb_pos >= 0) {
        int xp = x0 + (int)((long)(x1 - x0) * st->pb_pos / 1000), k, n = 8;
        /* the played part in the theme colours, left to right */
        for (k = 0; k < n; k++) {
            int a = x0 + (xp - x0) * k / n, e = x0 + (xp - x0) * (k + 1) / n;
            if (e > a) rg_rrect(b, a, y - t / 2, e + (k < n - 1 ? FX : 0), y + t / 2, k == 0 || k == n - 1 ? t / 2 : 0,
                                mixc(st->grad[4], st->grad[0], k, n - 1), 255);
        }
        /* a little smaller than the volume knob: it sits just above the buttons */
        rg_disc(b, xp, y + FX, t * 15 / 10, BLACK, 90);
        rg_disc(b, xp, y, t * 15 / 10, WHITE, 255);
        rg_disc(b, xp, y, t * 7 / 10, mixc(st->grad[2], st->grad[2], 0, 1), 255);
    }
}

/* the volume text's size (the figures' is 40% larger) */
/* the volume text's size: 5/7 of the figures', and up to 40% more in a
   small window, where it would otherwise be hard to read (the extra fades
   out as the window grows, by about twice the smallest height) */
static int vol_px(const struct HQState *st)
{
    int p = st->perf_px, base = p * 5 / 7, k = 22 - p;
    if (k < 0) k = 0;
    if (k > 15) k = 15;
    return base + base * 2 * k / 75;        /* 40% at k = 15 */
}
#define VOL_PX(st) vol_px(st)

/* the volume text's top, below the slider's knob */
static int vol_text_dy(const struct HQState *st)
{
    return st->pb_t * 2 + VOL_PX(st) / 4;
}

static void draw_volume(struct RBuf *b, const struct HQState *st)
{
    int x0 = TOFX(st->vol_x0), x1 = TOFX(st->vol_x1), y = TOFX(st->vol_y), t = TOFX(st->pb_t);
    int ix = TOFX(st->vol_icon_x), r = TOFX(st->vol_r), xp, k;
    if (st->vol_x1 <= st->vol_x0) return;
    /* speaker: a box and a cone, then three bars that light with the volume */
    {
        int p[8];
        rgb_t c = st->vol ? WHITE : RGB(150, 150, 160);
        rg_rrect(b, ix - r, y - r * 4 / 10, ix - r * 4 / 10, y + r * 4 / 10, r / 8, c, 235);
        p[0] = ix - r * 5 / 10; p[1] = y - r * 4 / 10;
        p[2] = ix + r * 2 / 10; p[3] = y - r;
        p[4] = ix + r * 2 / 10; p[5] = y + r;
        p[6] = ix - r * 5 / 10; p[7] = y + r * 4 / 10;
        rg_poly(b, p, 4, c, 235);
        for (k = 0; k < 3; k++) {
            int bx = ix + r * (45 + k * 30) / 100, bh = r * (3 + k * 3) / 10;
            int lit = st->vol > k * 21;
            rg_rrect(b, bx, y - bh, bx + r / 6 + FX / 2, y + bh, r / 12, lit ? WHITE : RGB(120, 120, 130), lit ? 220 : 90);
        }
        if (!st->vol) rg_capsule(b, ix - r, y + r, ix + r, y - r, r / 10 + FX / 2, RGB(255, 90, 80), 255);
    }
    rg_rrect(b, x0, y - t / 2 + FX, x1, y + t / 2 + FX, t / 2, BLACK, 80);
    rg_rrect(b, x0, y - t / 2, x1, y + t / 2, t / 2, RGB(255, 255, 255), 45);
    xp = x0 + (int)((long)(x1 - x0) * st->vol / 64);
    if (xp > x0) rg_rrect(b, x0, y - t / 2, xp, y + t / 2, t / 2, mixc(st->grad[3], st->grad[1], st->vol, 64), 255);
    rg_disc(b, xp, y + FX, t * 17 / 10, BLACK, 90);
    rg_disc(b, xp, y, t * 17 / 10, WHITE, 255);
    /* below the slider, centred: the volume when it isn't full */
    if (st->vol < 64 && VOL_PX(st) > 4) {
        char v[20];
        int w, tx, ty, o = VOL_PX(st) / 14 + 1;
        if (fpx_vol != VOL_PX(st)) { rf_close(f_vol); f_vol = rf_open(&font_book, VOL_PX(st)); fpx_vol = VOL_PX(st); }
        if (f_vol) {
            {   /* "volume N%" without sprintf (not in the PPC and ARM builds) */
                int pc = st->vol * 100 / 64, k = 7;
                memcpy(v, "volume ", 7);
                if (pc >= 10) v[k++] = (char)('0' + pc / 10);
                v[k++] = (char)('0' + pc % 10);
                v[k++] = '%'; v[k] = 0;
            }
            w = rf_width(f_vol, v);
            tx = (st->vol_x0 + st->vol_x1) / 2 - w / 2;
            ty = st->vol_y + vol_text_dy(st) + rf_ascent(f_vol);
            rf_text(b, f_vol, tx + o, ty + o, v, st->w, BLACK, 110);
            rf_text(b, f_vol, tx, ty, v, st->w, RGB(225, 228, 240), 255);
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
    h = h * 31 + st->w; h = h * 31 + st->h;
    h = h * 31 + st->play_icon; h = h * 31 + st->fav; h = h * 31 + st->mode_icon;
    h = h * 31 + st->shuffle * 2 + st->repeat;
    h = h * 31 + st->artist_is_error; h = h * 31 + st->borderless;
    h = h * 31 + st->paused;
    h = h * 31 + (st->title_scroll ? 2 : st->title_alt);
    h = h * 31 + (unsigned long)(size_t)st->grad;
    for (i = 0; i < HQB_N; i++) h = h * 31 + st->btn[i].pressed * 7 + st->btn[i].r;
    return h;
}

#define AW_TITLE_TAIL 300

static void text_shadowed(struct RFont *f, int x, int y, const char *s, int maxw, rgb_t c, int px)
{
    int o = px / 14 + 1;
    if (!f || !s || !*s) return;
    rf_text(&ov, f, x + o, y + o, s, maxw, BLACK, 110);
    rf_text(&ov, f, x, y, s, maxw, c, 255);
}

/* the status text under a thin line, going on to a second line when it
   doesn't fit: at the last "   " between two parts that fits, else at a space */
static void status_text(const struct HQState *st)
{
    int x = st->status_x ? st->status_x : st->text_x, y = st->status_y + rf_ascent(f_status);
    int lh = rf_height(f_status) * 105 / 100, ly = st->status_y - st->status_px / 4, i, n, cut = 0, sp = -1;
    const char *s = st->status;
    char first[200];
    /* the line */
    rg_rect(&ov, x, ly, x + st->status_maxw - 1, ly, RGB(255, 255, 255), 70);
    if (!s || !*s) return;
    if (rf_width(f_status, s) <= st->status_maxw) { text_shadowed(f_status, x, y, s, st->status_maxw, WHITE, st->status_px); return; }
    n = (int)strlen(s);
    if (n > (int)sizeof(first) - 1) n = sizeof(first) - 1;
    for (i = 1; i < n; i++) {
        if (s[i] != ' ') continue;
        memcpy(first, s, i); first[i] = 0;
        if (rf_width(f_status, first) > st->status_maxw) break;
        sp = i;
        if (s[i - 1] != ' ' && s[i + 1] == ' ') cut = i;    /* the start of a "   " */
    }
    if (!cut) cut = sp > 0 ? sp : n;
    memcpy(first, s, cut); first[cut] = 0;
    text_shadowed(f_status, x, y, first, st->status_maxw, WHITE, st->status_px);
    while (s[cut] == ' ') cut++;
    text_shadowed(f_status, x, y + lh, s + cut, st->status_maxw, WHITE, st->status_px);
}

/* only the status text changed (every second, for the clock): redraw just
   its rows of the overlay instead of all of it */
static int status_only(const struct HQState *st)
{
    int y, y0 = st->status_y - st->status_px / 4 - 2, y1 = st->h;
    if (st->borderless || !f_status || fpx_status != st->status_px) return 0;   /* the grip sits there */
    if (y0 < 0) y0 = 0;
    for (y = y0; y < y1; y++) {
        uint32_t *p = ov.px + y * ov.w;
        if (ov_x1[y] >= 0) memset(p + ov_x0[y], 0, (size_t)(ov_x1[y] - ov_x0[y] + 1) * 4);
    }
    status_text(st);
    for (y = y0; y < y1; y++) {
        const uint32_t *p = ov.px + y * ov.w;
        int a = 0, b = ov.w - 1;
        while (a < ov.w && !(p[a] >> 24)) a++;
        while (b > a && !(p[b] >> 24)) b--;
        ov_x0[y] = a;
        ov_x1[y] = a < ov.w ? b : -1;
    }
    return 1;
}

static int perf_box(const struct HQState *st, int *x0, int *y0, int *x1, int *y1);
static void draw_perf(struct RBuf *b, const struct HQState *st);

/* a long title sliding along (fast machines): held at its start for 10
   seconds, slides left until its end shows, held 2 seconds, slides back
   twice as fast. Returns how far it is moved, in pixels (0: it fits). */
static int title_slide(const struct HQState *st)
{
    long over, v, mv, back, per, t;
    if (!st->title_scroll || !f_title || !st->title || st->text_maxw <= 0) return 0;
    over = rf_width(f_title, st->title) - st->text_maxw;
    if (over <= 0) return 0;
    v = st->title_px * 3 / 2;                   /* pixels a second */
    if (v < 24) v = 24;
    mv = over * 1000 / v;
    back = mv / 2;
    per = 10000 + mv + 2000 + back;
    t = (long)(st->title_ms % (unsigned long)per);
    if (t < 10000) return 0;
    t -= 10000;
    if (t < mv) return (int)(over * t / mv);
    t -= mv;
    if (t < 2000) return (int)over;
    t -= 2000;
    return (int)(over - over * t / (back ? back : 1));
}

/* the box the title sits in (its shadow included) */
static void title_box(const struct HQState *st, int *x0, int *y0, int *x1, int *y1)
{
    int o = st->title_px / 14 + 1;
    *x0 = st->text_x; *x1 = st->text_x + st->text_maxw + o;
    *y0 = st->title_y - st->title_px / 4; *y1 = st->title_y + rf_height(f_title) + o + 2;
    if (*x0 < 0) *x0 = 0;
    if (*y0 < 0) *y0 = 0;
    if (*x1 > ov.w) *x1 = ov.w;
    if (*y1 > ov.h) *y1 = ov.h;
}

/* the sliding title, clipped to its box */
static void draw_title_slid(const struct HQState *st, int off)
{
    int x0, y0, x1, y1;
    title_box(st, &x0, &y0, &x1, &y1);
    ov.cx0 = x0; ov.cy0 = y0; ov.cx1 = x1; ov.cy1 = y1;
    text_shadowed(f_title, st->text_x - off, st->title_y + rf_ascent(f_title), st->title,
                  rf_width(f_title, st->title) + 8, WHITE, st->title_px);
    ov.cx1 = 0;
    title_off = off;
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

    if (f_title) {
        /* a title too long for its space: now and then its end instead,
           "...", then as much of the end as fits */
        const char *t = st->title;
        static char tail[AW_TITLE_TAIL];
        if (st->title_scroll && t && rf_width(f_title, t) > st->text_maxw) {
            draw_title_slid(st, title_slide(st));
            t = NULL;
        } else if (st->title_alt && t && rf_width(f_title, t) > st->text_maxw) {
            const char *p = t;
            while (*p) {
                {   /* no strcpy/strncat in the PowerPC and ARM modules */
                    int k = 3;
                    const char *q = p;
                    tail[0] = tail[1] = tail[2] = '.';
                    while (*q && k < (int)sizeof(tail) - 1) tail[k++] = *q++;
                    tail[k] = 0;
                }
                if (rf_width(f_title, tail) <= st->text_maxw) break;
                p += ((unsigned char)*p == AW_WIDE && p[1]) ? 2 : 1;    /* a Cyrillic letter is two bytes */
            }
            if (*p) t = tail;
        }
        if (t) text_shadowed(f_title, st->text_x, st->title_y + rf_ascent(f_title), t, st->text_maxw, WHITE, st->title_px);
    }
    if (f_artist) text_shadowed(f_artist, st->text_x, st->artist_y + rf_ascent(f_artist), st->artist, st->artist_maxw,
                                st->artist_is_error ? RGB(255, 170, 70) : WHITE, st->artist_px);
    if (f_status) status_text(st);
    /* the decoder figures under the buttons */
    {
        int fx0, fy0, fx1, fy1;
        if (perf_box(st, &fx0, &fy0, &fx1, &fy1)) {
            ov.cx0 = fx0; ov.cy0 = fy0; ov.cx1 = fx1; ov.cy1 = fy1;
            draw_perf(&ov, st);
            ov.cx1 = 0;
        }
        perf_key = hash_str(5381, st->perf) * 31 + st->perf_px;
    }
    /* paused: the word over the middle of the visualiser */
    if (st->paused && f_title && st->vw > 0 && st->vh > 0) {
        const char *p = "Paused";
        int w = rf_width(f_title, p);
        int x = st->vx + (st->vw - w) / 2;
        int y = st->vy + (st->vh - rf_height(f_title)) / 2 + rf_ascent(f_title);
        int px = st->title_px / 2, py = st->title_px / 5, top = y - rf_ascent(f_title);
        /* on a dark pill, so it reads over a lit visualiser */
        rg_rrect(&ov, TOFX(x - px), TOFX(top - py), TOFX(x + w + px), TOFX(top + rf_height(f_title) + py),
                 TOFX(rf_height(f_title) + 2 * py) / 2, BLACK, 150);
        text_shadowed(f_title, x, y, p, st->vw, WHITE, st->title_px);
    }

    /* transport: glass discs */
    for (i = HQB_PREV; i <= HQB_NEXT; i++) {
        int cx = TOFX(st->btn[i].cx), cy = TOFX(st->btn[i].cy), r = TOFX(st->btn[i].r);
        int s = r / 2, sh = FX + r / 40, t = r / 9;
        int pressed = st->btn[i].pressed;
        rg_disc(&ov, cx, cy, r, RGB(255, 255, 255), pressed ? 70 : 26);
        rg_ring(&ov, cx, cy, r - FX, FX + r / 45, ring, pressed ? 230 : 150);
        {   /* liquid glass: a specular highlight across the top */
            int k;
            for (k = 0; k < 4; k++)
                rg_rrect(&ov, cx - r * (72 - k * 6) / 100, cy - r * 88 / 100 + k * r / 20,
                         cx + r * (72 - k * 6) / 100, cy - r * (20 + k * 6) / 100, r * 30 / 100, WHITE, 20);
        }
        /* Battery Buddy media card icons: u = 0.17 of the button's diameter */
        {
            int u = r * 34 / 100, k, pass;
            for (pass = 0; pass < 3; pass++) {
                /* two soft shadow layers, then the white icon */
                int dy = pass == 0 ? sh * 2 : pass == 1 ? sh : 0, g = pass == 0 ? FX : pass == 1 ? FX / 2 : 0;
                rgb_t c = pass < 2 ? BLACK : WHITE;
                int al = pass == 0 ? 40 : pass == 1 ? 60 : 255;
                if (i == HQB_PREV || i == HQB_NEXT) {
                    int sg = i == HQB_NEXT ? 1 : -1, p[6];
                    p[0] = cx + sg * (u + g); p[1] = cy + dy;
                    p[2] = cx - sg * (u * 6 / 10 + g); p[3] = cy - u * 125 / 100 - g + dy;
                    p[4] = cx - sg * (u * 6 / 10 + g); p[5] = cy + u * 125 / 100 + g + dy;
                    rg_poly(&ov, p, 3, c, al);
                    k = cx + sg * u * 11 / 10;
                    rg_rrect(&ov, k - u / 5 - g, cy - u * 125 / 100 - g + dy, k + u / 5 + g, cy + u * 125 / 100 + g + dy,
                             u * 12 / 100 + g, c, al);
                } else if (st->play_icon == HQI_PAUSE) {
                    rg_rrect(&ov, cx - u - g, cy - u * 13 / 10 - g + dy, cx - u / 4 + g, cy + u * 13 / 10 + g + dy, u * 18 / 100 + g, c, al);
                    rg_rrect(&ov, cx + u / 4 - g, cy - u * 13 / 10 - g + dy, cx + u + g, cy + u * 13 / 10 + g + dy, u * 18 / 100 + g, c, al);
                } else if (st->play_icon == HQI_STOP) {
                    rg_rrect(&ov, cx - u - g, cy - u - g + dy, cx + u + g, cy + u + g + dy, u * 22 / 100 + g, c, al);
                } else {
                    int p[6];
                    p[0] = cx - u * 8 / 10 - g; p[1] = cy - u * 14 / 10 - g + dy;
                    p[2] = cx + u * 13 / 10 + g; p[3] = cy + dy;
                    p[4] = cx - u * 8 / 10 - g; p[5] = cy + u * 14 / 10 + g + dy;
                    rg_poly(&ov, p, 3, c, al);
                }
            }
            (void)s; (void)t;
        }
    }

    /* shuffle and repeat, at the left of the transport: icons without
       circles, bright when on and faint when off; shadow first */
    for (i = HQB_SHUF; i <= HQB_REP; i++) {
        int pass, k;
        if (st->btn[i].r <= 0) continue;
        if (st->btn[i].pressed)
            rg_disc(&ov, TOFX(st->btn[i].cx), TOFX(st->btn[i].cy), TOFX(st->btn[i].r) * 12 / 10, WHITE, 45);
        for (pass = 0; pass < 2; pass++) {
            int on = i == HQB_SHUF ? st->shuffle : st->repeat;
            int dy = pass ? 0 : TOFX(st->h) / 180 + FX / 2, sh = !pass;
            rgb_t c = sh ? BLACK : WHITE;
            int al = sh ? (on ? 110 : 50) : (on ? 255 : 90);
            int bs = TOFX(st->btn[i].r) * 25 / 10, cx = TOFX(st->btn[i].cx), cy = TOFX(st->btn[i].cy) + dy;
            int t = bs * 6 / 100, a = bs * 9 / 100, p[8];
            if (t < FX) t = FX;
            if (i == HQB_REP) {
                /* top: up the left side, then right to an arrowhead */
                rg_rrect(&ov, cx - bs * 30 / 100, cy - bs * 14 / 100, cx - bs * 30 / 100 + t, cy + bs * 4 / 100, t / 2, c, al);
                rg_rrect(&ov, cx - bs * 30 / 100, cy - bs * 14 / 100, cx + bs * 18 / 100, cy - bs * 14 / 100 + t, t / 2, c, al);
                p[0] = cx + bs * 16 / 100; p[1] = cy - bs * 14 / 100 + t / 2 - a;
                p[2] = cx + bs * 30 / 100; p[3] = cy - bs * 14 / 100 + t / 2;
                p[4] = cx + bs * 16 / 100; p[5] = cy - bs * 14 / 100 + t / 2 + a;
                rg_poly(&ov, p, 3, c, al);
                /* bottom: down the right side, then left to an arrowhead */
                rg_rrect(&ov, cx + bs * 30 / 100 - t, cy - bs * 4 / 100, cx + bs * 30 / 100, cy + bs * 14 / 100, t / 2, c, al);
                rg_rrect(&ov, cx - bs * 18 / 100, cy + bs * 14 / 100 - t, cx + bs * 30 / 100, cy + bs * 14 / 100, t / 2, c, al);
                p[0] = cx - bs * 16 / 100; p[1] = cy + bs * 14 / 100 - t / 2 - a;
                p[2] = cx - bs * 30 / 100; p[3] = cy + bs * 14 / 100 - t / 2;
                p[4] = cx - bs * 16 / 100; p[5] = cy + bs * 14 / 100 - t / 2 + a;
                rg_poly(&ov, p, 3, c, al);
            } else {
                /* two paths crossing, each ending in an arrowhead at the right */
                for (k = -1; k <= 1; k += 2) {
                    int ya = cy + k * bs * 14 / 100, yb = cy - k * bs * 14 / 100;
                    int xa = cx - bs * 30 / 100, xb = cx + bs * 16 / 100;
                    p[0] = xa; p[1] = ya - t / 2;
                    p[2] = xb; p[3] = yb - t / 2;
                    p[4] = xb; p[5] = yb + t / 2;
                    p[6] = xa; p[7] = ya + t / 2;
                    rg_poly(&ov, p, 4, c, al);
                    p[0] = xb - FX; p[1] = yb - a;
                    p[2] = cx + bs * 30 / 100; p[3] = yb;
                    p[4] = xb - FX; p[5] = yb + a;
                    rg_poly(&ov, p, 3, c, al);
                }
            }
        }
    }

    /* side buttons: Battery Buddy's media card icons, without the circles.
       bs is the icon's box (BB's button size); drawn twice, a soft shadow
       first and then the icon. */
    for (i = HQB_STAR; i <= HQB_LIST; i++)
        if (st->btn[i].pressed)
            rg_disc(&ov, TOFX(st->btn[i].cx), TOFX(st->btn[i].cy), TOFX(st->btn[i].r) * 12 / 10, WHITE, 45);
    {
        int pass;
        for (pass = 0; pass < 2; pass++) {
            int dy = pass ? 0 : TOFX(st->h) / 180 + FX / 2;
            int sh = !pass;                            /* shadow pass */
            rgb_t white = sh ? BLACK : WHITE;
            int al = sh ? 110 : 255;
            int k;
            {   /* favourites: a five-pointed star, yellow when the item is a favourite */
                int bs = TOFX(st->btn[HQB_STAR].r) * 25 / 10;
                int cx = TOFX(st->btn[HQB_STAR].cx), cy = TOFX(st->btn[HQB_STAR].cy) + bs / 50 + dy, p[20];
                static const short ca[10] = {0, 588, 951, 951, 588, 0, -588, -951, -951, -588};
                static const short sa[10] = {-1000, -809, -309, 309, 809, 1000, 809, 309, -309, -809};
                for (k = 0; k < 10; k++) {
                    int rr = (k % 2 == 0) ? bs * 31 / 100 : bs * 13 / 100;
                    p[k * 2] = cx + ca[k] * rr / 1000;
                    p[k * 2 + 1] = cy + sa[k] * rr / 1000;
                }
                rg_poly(&ov, p, 10, sh ? BLACK : (st->fav ? RGB(255, 200, 61) : WHITE),
                        sh ? al : (st->fav ? 255 : 150));
            }
            {   /* visualiser: three equalizer bars (or its mirror / wave form) */
                int bs = TOFX(st->btn[HQB_MODE].r) * 25 / 10;
                int cx = TOFX(st->btn[HQB_MODE].cx), cy = TOFX(st->btn[HQB_MODE].cy) + dy;
                int bw = bs * 12 / 100, bx = cx - bw * 21 / 10 - bw / 2 + bw / 2, bb = cy + bs * 20 / 100;
                static const unsigned char hs[3] = {34, 50, 26};
                bx = cx - (bw * 21 / 10 * 2 + bw) / 2;
                for (k = 0; k < 3; k++) {
                    int x = bx + k * bw * 21 / 10, hh = bs * hs[k] / 100;
                    if (st->mode_icon == 1)       /* mirror: centred */
                        rg_rrect(&ov, x, cy - hh / 2 - bs / 20, x + bw, cy + hh / 2 - bs / 20, bw / 2, white, al);
                    else if (st->mode_icon == 2)  /* wave: up, down, up */
                        rg_rrect(&ov, x, k == 1 ? cy - bs / 20 : cy - hh / 2 - bs / 20, x + bw,
                                 k == 1 ? cy + hh / 2 : cy, bw / 2, white, al);
                    else
                        rg_rrect(&ov, x, bb - hh, x + bw, bb, bw / 2, white, al);
                }
            }
            {   /* colours: three dots in the colours of the current set */
                int bs = TOFX(st->btn[HQB_THEME].r) * 25 / 10;
                int cx = TOFX(st->btn[HQB_THEME].cx), cy = TOFX(st->btn[HQB_THEME].cy) + dy;
                int dr = bs / 10;
                for (k = 0; k < 3; k++)
                    rg_disc(&ov, cx + (k - 1) * dr * 25 / 10, cy, dr,
                            sh ? BLACK : mixc(st->grad[k == 0 ? 4 : k == 1 ? 2 : 0], st->grad[0], 0, 1), al);
            }
            {   /* playlist: a music note */
                int bs = TOFX(st->btn[HQB_LIST].r) * 25 / 10;
                int nx = TOFX(st->btn[HQB_LIST].cx), ny = TOFX(st->btn[HQB_LIST].cy) + dy, p[8];
                /* head: an oval, drawn as a wide rounded box */
                rg_rrect(&ov, nx - bs * 22 / 100, ny + bs * 6 / 100, nx - bs * 2 / 100, ny + bs * 22 / 100, bs * 8 / 100, white, al);
                rg_rect(&ov, (nx - bs * 6 / 100) / FX, (ny - bs * 24 / 100) / FX, (nx - bs * 2 / 100) / FX - 1 > (nx - bs * 6 / 100) / FX
                        ? (nx - bs * 2 / 100) / FX - 1 : (nx - bs * 6 / 100) / FX, (ny + bs * 14 / 100) / FX, white, al);
                p[0] = nx - bs * 2 / 100; p[1] = ny - bs * 24 / 100;
                p[2] = nx + bs * 20 / 100; p[3] = ny - bs * 10 / 100;
                p[4] = nx + bs * 20 / 100; p[5] = ny - bs * 2 / 100;
                p[6] = nx - bs * 2 / 100; p[7] = ny - bs * 14 / 100;
                rg_poly(&ov, p, 4, white, al);
            }
        }
    }
    if (st->borderless) {
        int cx = TOFX(st->btn[HQB_CLOSE].cx), cy = TOFX(st->btn[HQB_CLOSE].cy), r = TOFX(st->btn[HQB_CLOSE].r);
        /* the close gadget as on an AmigaOS window: a box with a small square
           in the middle, in the theme's colours */
        int s = r * 62 / 100, t = r / 9 + FX / 2, q = s * 38 / 100;
        rg_rrect(&ov, cx - s, cy - s, cx + s, cy + s, 0, RGB(255, 255, 255), st->btn[HQB_CLOSE].pressed ? 70 : 18);
        rg_rrect(&ov, cx - s, cy - s, cx + s, cy - s + t, 0, ring, 200);
        rg_rrect(&ov, cx - s, cy + s - t, cx + s, cy + s, 0, ring, 200);
        rg_rrect(&ov, cx - s, cy - s + t, cx - s + t, cy + s - t, 0, ring, 200);
        rg_rrect(&ov, cx + s - t, cy - s + t, cx + s, cy + s - t, 0, ring, 200);
        rg_rrect(&ov, cx - q, cy - q, cx + q, cy + q, 0, WHITE, 255);
        {   /* resize grip (15% smaller than it was) */
            int x1 = TOFX(st->w - st->h / 16), y1 = TOFX(st->h - st->h / 16), g = TOFX(st->h) * 85 / 1400;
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

/* one frame of a visualiser style by tiles; 0: do it the whole way */
static int tiles_frame(struct HQState *st, uint32_t *px)
{
    struct RBuf out;
    int w = (st->vw + TILE - 1) / TILE, h = (st->vh + TILE - 1) / TILE, y, ty, tx, n = 0, i;
    uint32_t *t;
    if (!th_prev || tl_w != w || tl_h != h || tl_x0 != st->vx || tl_y0 != st->vy) {
        free(th_prev); free(th_cur); free(tdirty);
        th_prev = malloc((size_t)w * h * 4);
        th_cur = malloc((size_t)w * h * 4);
        tdirty = malloc((size_t)w * h);
        if (!th_prev || !th_cur || !tdirty) {
            free(th_prev); free(th_cur); free(tdirty);
            th_prev = th_cur = NULL; tdirty = NULL; tl_valid = 0; return 0;
        }
        tl_w = w; tl_h = h; tl_x0 = st->vx; tl_y0 = st->vy;
        tl_valid = 0;
    }
    tl_x1 = st->vx + st->vw; tl_y1 = st->vy + st->vh;
    if (tl_x1 > st->w) tl_x1 = st->w;
    if (tl_y1 > st->h) tl_y1 = st->h;
    if (tl_x1 <= st->vx || tl_y1 <= st->vy || st->vx < 0 || st->vy < 0) return 0;   /* off the buffer */
    memset(&out, 0, sizeof(out));
    out.px = px; out.w = st->w; out.h = st->h;

    /* what each tile will hold */
    for (i = 0; i < w * h; i++) th_cur[i] = 0x811c9dc5UL;
    cv_pass = 1;
    draw_viz(&out, st);
    for (i = 0; i < w * h; i++) tdirty[i] = !tl_valid || th_cur[i] != th_prev[i];

    /* the background back under the changed tiles */
    for (ty = 0; ty < h; ty++)
        for (tx = 0; tx < w; tx++) {
            int ya, yb, xa, xb, k;
            if (!tdirty[ty * w + tx]) continue;
            k = tx;
            while (k + 1 < w && tdirty[ty * w + k + 1]) k++;
            xa = st->vx + tx * TILE; xb = st->vx + (k + 1) * TILE;
            ya = st->vy + ty * TILE; yb = ya + TILE;
            if (xb > tl_x1) xb = tl_x1;
            if (yb > tl_y1) yb = tl_y1;
            if (xa < 0) xa = 0;
            /* tiles past the buffer's edge (the visualiser can reach past it
               while a window is resized): nothing to put back */
            if (xb > xa)
                for (y = ya < 0 ? 0 : ya; y < yb; y++)
                    memcpy(px + y * st->w + xa, bg.px + y * st->w + xa, (size_t)(xb - xa) * 4);
            tx = k;
        }
    cv_pass = 2;
    draw_viz(&out, st);
    cv_pass = 0;
    /* and the overlay (text over the visualiser, "Paused") back on them */
    for (ty = 0; ty < h; ty++)
        for (tx = 0; tx < w; tx++) {
            int ya, xa, xb, k;
            if (!tdirty[ty * w + tx]) continue;
            k = tx;
            while (k + 1 < w && tdirty[ty * w + k + 1]) k++;
            xa = st->vx + tx * TILE; xb = st->vx + (k + 1) * TILE;
            ya = st->vy + ty * TILE;
            if (xb > tl_x1) xb = tl_x1;
            rg_over_rect(&out, &ov, ov_x0, ov_x1, xa, ya, xb, ya + TILE < tl_y1 ? ya + TILE : tl_y1);
            tx = k;
        }

    /* send the changed tiles: runs per tile row, merged with the row above
       when they line up */
    st->dirty_x = st->dirty_y = st->dirty_w = st->dirty_h = 0;
    st->nrects = 0;
    for (ty = 0; ty < h; ty++)
        for (tx = 0; tx < w; tx++) {
            int k, xa, xb, ya, yb, j;
            if (!tdirty[ty * w + tx]) continue;
            k = tx;
            while (k + 1 < w && tdirty[ty * w + k + 1]) k++;
            xa = st->vx + tx * TILE; xb = st->vx + (k + 1) * TILE;
            ya = st->vy + ty * TILE; yb = ya + TILE;
            if (xb > tl_x1) xb = tl_x1;
            if (yb > tl_y1) yb = tl_y1;
            if (xa < 0) xa = 0;
            if (ya < 0) ya = 0;
            if (xb <= xa || yb <= ya) { tx = k; continue; }
            for (j = 0; j < st->nrects; j++)       /* the same run one row up */
                if (st->rects[j].x == xa && st->rects[j].w == xb - xa && st->rects[j].y + st->rects[j].h == ya) break;
            if (j < st->nrects) st->rects[j].h += yb - ya;
            else if (st->nrects < HQ_MAX_RECTS) {
                st->rects[st->nrects].x = xa; st->rects[st->nrects].y = ya;
                st->rects[st->nrects].w = xb - xa; st->rects[st->nrects].h = yb - ya;
                st->nrects++;
            } else n = 1;                          /* too many: send the whole area */
            tx = k;
        }
    if (n) {
        /* too many pieces: one span per tile row, from its first changed
           tile to its last, merged with the row above when they line up */
        st->nrects = 0;
        for (ty = 0; ty < h; ty++) {
            int a0 = -1, a1 = -1, xa, xb, ya, yb, j;
            for (tx = 0; tx < w; tx++)
                if (tdirty[ty * w + tx]) { if (a0 < 0) a0 = tx; a1 = tx; }
            if (a0 < 0) continue;
            xa = st->vx + a0 * TILE; xb = st->vx + (a1 + 1) * TILE;
            ya = st->vy + ty * TILE; yb = ya + TILE;
            if (xb > tl_x1) xb = tl_x1;
            if (yb > tl_y1) yb = tl_y1;
            if (xa < 0) xa = 0;
            if (ya < 0) ya = 0;
            if (xb <= xa || yb <= ya) continue;
            j = st->nrects - 1;
            if (j >= 0 && st->rects[j].x == xa && st->rects[j].w == xb - xa && st->rects[j].y + st->rects[j].h == ya)
                st->rects[j].h += yb - ya;
            else if (st->nrects < HQ_MAX_RECTS) {
                st->rects[st->nrects].x = xa; st->rects[st->nrects].y = ya;
                st->rects[st->nrects].w = xb - xa; st->rects[st->nrects].h = yb - ya;
                st->nrects++;
            } else {
                st->nrects = 0;
                st->dirty_x = st->vx; st->dirty_y = st->vy; st->dirty_w = tl_x1 - st->vx; st->dirty_h = tl_y1 - st->vy;
                break;
            }
        }
    }
    t = th_prev; th_prev = th_cur; th_cur = t;
    tl_valid = 1;
    return 1;
}

/* ---- the decoder figures under the buttons ------------------------------ */

/* their box: right-aligned at perf_x, up to four lines, kept above the
   visualiser; 0 if there is no room */
static int perf_box(const struct HQState *st, int *x0, int *y0, int *x1, int *y1)
{
    int lh = st->perf_px * 110 / 100;
    if (st->perf_px <= 4 || st->perf_maxw <= 0) return 0;
    *x0 = st->perf_x - st->perf_maxw - 2; *x1 = st->perf_x + 3;
    *y0 = st->perf_y - 2; *y1 = st->perf_y + 4 * lh + st->perf_px / 3 + 2;
    if (*x0 < 0) *x0 = 0;
    if (*y0 < 0) *y0 = 0;
    if (*x1 > st->w) *x1 = st->w;
    {   /* it may reach down over the visualiser (its right end is rarely
           that high), but not past it to the seek bar */
        int lim = st->vy + st->vh;
        if (lim > st->pb_y - st->pb_t * 3) lim = st->pb_y - st->pb_t * 3;
        if (*y1 > lim - 1) *y1 = lim - 1;
    }
    return *x1 > *x0 && *y1 > *y0;
}

/* one line of figures split as "label number unit": "PPC decode" "10.8" "%",
   "Buffer" "153" " KB". The number is the last word starting with a digit.
   Returns 0 when the line has none. */
static int perf_split(const char *line, int *lab_end, int *num0, int *num1)
{
    int i, n = -1;
    for (i = 0; line[i]; i++)
        if ((i == 0 || line[i - 1] == ' ') && line[i] >= '0' && line[i] <= '9') n = i;
    if (n <= 0) return 0;
    *lab_end = n - 1;
    *num0 = n;
    for (i = n; (line[i] >= '0' && line[i] <= '9') || line[i] == '.'; i++) ;
    *num1 = i;
    return 1;
}

static int sub_width(struct RFont *f, const char *s, int a, int b)
{
    char t[64];
    int k = 0;
    while (a < b && k < (int)sizeof(t) - 1) t[k++] = s[a++];
    t[k] = 0;
    return k ? rf_width(f, t) : 0;
}

static void perf_text(struct RBuf *b, const struct HQState *st, int x, int y, const char *s, int a, int e, int o)
{
    char t[64];
    int k = 0;
    while (a < e && k < (int)sizeof(t) - 1) t[k++] = s[a++];
    t[k] = 0;
    if (!k) return;
    rf_text(b, f_perf, x + o, y + o, t, st->perf_maxw, BLACK, 110);
    rf_text(b, f_perf, x, y, t, st->perf_maxw, RGB(225, 228, 240), 255);
}

/* the figures, right-aligned under the buttons. Lines with a number are set
   in columns: the labels, the numbers lined up on their right edge, then
   their units ("%", "KB") */
/* the columns' widths for these lines at the font's size now: labels,
   numbers (room for "99.9" at least), units; returns the whole width,
   0 when no line has a number */
static int perf_cols(char lines[][64], int nl, int *wl, int *wn, int *wu, int *sp)
{
    int i;
    *wl = *wn = *wu = 0;
    for (i = 0; i < nl; i++) {
        int le, n0, n1, w;
        if (!perf_split(lines[i], &le, &n0, &n1)) continue;
        w = sub_width(f_perf, lines[i], 0, le); if (w > *wl) *wl = w;
        w = sub_width(f_perf, lines[i], n0, n1); if (w > *wn) *wn = w;
        w = sub_width(f_perf, lines[i], n1, (int)strlen(lines[i])); if (w > *wu) *wu = w;
    }
    if (!*wl) return 0;
    /* so the labels don't move when a figure gains or loses a digit */
    i = rf_width(f_perf, "99.9");
    if (i > *wn) *wn = i;
    *sp = rf_width(f_perf, " ");
    return *wl + *sp + *wn + *wu;
}

static void perf_font(int px)
{
    if (fpx_perf != px) { rf_close(f_perf); f_perf = rf_open(&font_book, px); fpx_perf = px; }
}

/* the figures, right-aligned under the buttons. Lines with a number are set
   in columns: the labels, the numbers lined up on their right edge, then
   their units ("%", "KB") ending at the right edge. Where the columns don't
   fit (a narrow window, the standard window's frame), the text is made
   smaller until they do. */
static void draw_perf(struct RBuf *b, const struct HQState *st)
{
    static unsigned long fit_key;
    static int fit_px;
    const char *s = st->perf;
    char lines[4][64];
    int nl = 0, i, y, lh, bx0, by0, bx1, by1, o, px;
    int wl = 0, wn = 0, wu = 0, sp = 0, numx, labx, tw;
    unsigned long key;
    if (!s || !*s || !perf_box(st, &bx0, &by0, &bx1, &by1)) return;
    while (*s && nl < 4) {
        int k = 0;
        while (*s && *s != '\n' && k < 63) lines[nl][k++] = *s++;
        lines[nl][k] = 0;
        if (*s == '\n') s++;
        nl++;
    }
    /* the size, worked out again only when the space or the labels change */
    key = (unsigned long)st->perf_maxw * 977 + st->perf_px;
    for (i = 0; i < nl; i++) {
        int le, n0, n1;
        if (perf_split(lines[i], &le, &n0, &n1)) { lines[i][le] = 0; key = hash_str(key, lines[i]); lines[i][le] = ' '; }
        else key = hash_str(key, lines[i]);
    }
    if (key != fit_key || !fit_px) {
        int min = st->perf_px * 65 / 100;
        px = st->perf_px;
        perf_font(px);
        if (!f_perf) return;
        tw = perf_cols(lines, nl, &wl, &wn, &wu, &sp);
        if (tw > st->perf_maxw && px > min) {
            px = px * st->perf_maxw / tw;
            if (px < min) px = min;
            for (;;) {
                perf_font(px);
                if (!f_perf) return;
                if (perf_cols(lines, nl, &wl, &wn, &wu, &sp) <= st->perf_maxw || px <= min) break;
                px--;
            }
        }
        fit_key = key;
        fit_px = px;
    }
    perf_font(fit_px);
    if (!f_perf) return;
    tw = perf_cols(lines, nl, &wl, &wn, &wu, &sp);
    lh = fit_px * 110 / 100;
    o = fit_px / 14 + 1;
    numx = st->perf_x - wu;                     /* the numbers' right edge */
    labx = numx - wn - sp - wl;                 /* the labels' left edge */
    y = st->perf_y + rf_ascent(f_perf);
    for (i = 0; i < nl; i++) {
        const char *line = lines[i];
        int le, n0, n1;
        if (y + rf_height(f_perf) - rf_ascent(f_perf) > by1) break;
        if (tw && perf_split(line, &le, &n0, &n1)) {
            perf_text(b, st, labx, y, line, 0, le, o);
            perf_text(b, st, numx - sub_width(f_perf, line, n0, n1), y, line, n0, n1, o);
            perf_text(b, st, st->perf_x - sub_width(f_perf, line, n1, (int)strlen(line)), y, line, n1, (int)strlen(line), o);
        } else {
            int w = rf_width(f_perf, line);
            if (w > st->perf_maxw) w = st->perf_maxw;
            perf_text(b, st, st->perf_x - w, y, line, 0, (int)strlen(line), o);
        }
        y += lh;
    }
}

/* does anything of the overlay ("Paused", or text in a narrow window) lie
   over the LED wall? Then a frame can't just redraw the cells: the overlay is
   blended in again each time, so the area is restored first */
static int ov_on_wall(const struct HQState *st)
{
    int y, gy1 = st->gy0 + st->rows * st->pitch;
    if (!ov_x1) return 0;
    for (y = st->gy0 < 0 ? 0 : st->gy0; y < gy1 && y < st->h; y++)
        if (ov_x1[y] >= 0 && ov_x1[y] >= st->gx0 && ov_x0[y] < st->gx0 + st->cols * st->pitch) return 1;
    return 0;
}

/* the figures changed: redraw them into the overlay and put the area under
   them back: the background with the overlay here, and the LED cells or
   visualiser tiles under the box marked so this frame draws them again */
static void ov_patch(const struct HQState *st, uint32_t *px, void *rect, int x0, int y0, int x1, int y1);

static void perf_update(const struct HQState *st, uint32_t *px, void *rect)
{
    unsigned long pk = hash_str(5381, st->perf) * 31 + st->perf_px;
    int x0, y0, x1, y1, y;
    if (pk == perf_key) return;
    perf_key = pk;
    if (!perf_box(st, &x0, &y0, &x1, &y1)) return;
    for (y = y0; y < y1; y++) memset(ov.px + y * ov.w + x0, 0, (size_t)(x1 - x0) * 4);
    ov.cx0 = x0; ov.cy0 = y0; ov.cx1 = x1; ov.cy1 = y1;
    draw_perf(&ov, st);
    ov.cx1 = 0;
    ov_patch(st, px, rect, x0, y0, x1, y1);
}

/* the overlay changed inside x0..x1, y0..y1: its row extents found again and
   the area put back on the picture (the LED cells or visualiser tiles under
   it marked so this frame draws them again) */
static void ov_patch(const struct HQState *st, uint32_t *px, void *rect, int x0, int y0, int x1, int y1)
{
    struct { int x, y, w, h; } *pr = rect;
    int y, x;
    for (y = y0; y < y1; y++) {
        const uint32_t *p = ov.px + y * ov.w;
        int a = 0, b = ov.w - 1;
        while (a < ov.w && !(p[a] >> 24)) a++;
        while (b > a && !(p[b] >> 24)) b--;
        ov_x0[y] = a;
        ov_x1[y] = a < ov.w ? b : -1;
    }
    for (y = y0; y < y1; y++) memcpy(px + y * st->w + x0, bg.px + y * st->w + x0, (size_t)(x1 - x0) * 4);
    {
        struct RBuf out;
        memset(&out, 0, sizeof(out));
        out.px = px; out.w = st->w; out.h = st->h;
        rg_over_rect(&out, &ov, ov_x0, ov_x1, x0, y0, x1, y1);
    }
    /* LED cells under the box: drawn again */
    if (cstate && cs_valid && st->mode < 3)
        for (x = 0; x < st->cols; x++)
            for (y = 0; y < st->rows; y++) {
                int cx = st->gx0 + x * st->pitch, cy = st->gy0 + y * st->pitch;
                if (cx < x1 && cx + st->cell > x0 && cy < y1 && cy + st->cell > y0)
                    cstate[x * st->rows + y] = 255;
            }
    /* visualiser tiles under it: likewise */
    if (th_prev && tl_valid && st->mode >= 3) {
        int tx, ty;
        for (ty = 0; ty < tl_h; ty++)
            for (tx = 0; tx < tl_w; tx++) {
                int ax = tl_x0 + tx * TILE, ay = tl_y0 + ty * TILE;
                if (ax < x1 && ax + TILE > x0 && ay < y1 && ay + TILE > y0) th_prev[ty * tl_w + tx] = 0;
            }
    }
    pr->x = x0; pr->y = y0; pr->w = x1 - x0; pr->h = y1 - y0;
}

/* the sliding title moved: drawn again where it is now */
static void title_update(const struct HQState *st, uint32_t *px, void *rect)
{
    int off, x0, y0, x1, y1, y;
    if (!st->title_scroll || !f_title || !ov_x0) return;
    off = title_slide(st);
    if (off == title_off || (!off && title_off < 0)) return;
    title_box(st, &x0, &y0, &x1, &y1);
    if (x1 <= x0 || y1 <= y0) return;
    for (y = y0; y < y1; y++) memset(ov.px + y * ov.w + x0, 0, (size_t)(x1 - x0) * 4);
    draw_title_slid(st, off);
    if (f_artist && st->artist_y < y1) {        /* the top of the line under it shares the box */
        ov.cx0 = x0; ov.cy0 = y0; ov.cx1 = x1; ov.cy1 = y1;
        text_shadowed(f_artist, st->text_x, st->artist_y + rf_ascent(f_artist), st->artist, st->artist_maxw,
                      st->artist_is_error ? RGB(255, 170, 70) : WHITE, st->artist_px);
        ov.cx1 = 0;
    }
    ov_patch(st, px, rect, x0, y0, x1, y1);
}

static void add_rect(struct HQState *st, int x, int y, int w, int h)
{
    if (st->nrects < HQ_MAX_RECTS) st->nrects++;
    else {                                      /* full: send a bigger last one */
        int k = HQ_MAX_RECTS - 1, ux0 = st->rects[k].x, uy0 = st->rects[k].y;
        int ux1 = ux0 + st->rects[k].w, uy1 = uy0 + st->rects[k].h, x1 = x + w, y1 = y + h;
        x = x < ux0 ? x : ux0; y = y < uy0 ? y : uy0;
        w = (x1 > ux1 ? x1 : ux1) - x; h = (y1 > uy1 ? y1 : uy1) - y;
    }
    st->rects[st->nrects - 1].x = x; st->rects[st->nrects - 1].y = y;
    st->rects[st->nrects - 1].w = w; st->rects[st->nrects - 1].h = h;
}

int hq_render(struct HQState *st, uint32_t *px)
{
    struct RBuf out;
    unsigned long key;
    memset(&out, 0, sizeof(out));
    out.px = px; out.w = st->w; out.h = st->h;      /* the status band below draws into it on every path */
    int bl = st->borderless, full = st->force_full, band = 0, x0 = 0, y0 = 0, x1 = 0, y1 = 0, y;
    struct { int x, y, w, h; } prect = { 0, 0, 0, 0 }, trect = { 0, 0, 0, 0 };
    unsigned long skey;

    if (!alloc_buf(&bg, st->w, st->h) || !alloc_buf(&ov, st->w, st->h)) { hq_free(); return 0; }
    if (bg_key_w != st->w || bg_key_h != st->h || bg_key_theme != (const void *)st->bg ||
        bg_key_bl != bl) {
        build_background(st);
        bg_key_w = st->w; bg_key_h = st->h; bg_key_theme = st->bg; bg_key_bl = bl;
        ov_valid = 0;
        free(ov_x0); free(ov_x1);
        ov_x0 = malloc(st->h * sizeof(short));
        ov_x1 = malloc(st->h * sizeof(short));
        if (!ov_x0 || !ov_x1) { hq_free(); return 0; }
        full = 1;
    }
    if (cell_key != st->cell) build_cellmask(st->cell);
    key = overlay_key(st);
    {   /* the seek bar counts as changed when its knob moves a whole pixel */
        long pbk = st->pb_pos < 0 ? st->pb_pos : 16 + (long)(st->pb_x1 - st->pb_x0) * st->pb_pos / 1000;
        skey = (hash_str(5381, st->status) * 31 + (unsigned long)(pbk + 10)) * 67 + (unsigned long)st->vol;
        band_parts = (pbk != ov_pb_key ? 2 : 0) | (st->vol != ov_vol_key ? 4 : 0);
        ov_pb_key = pbk; ov_vol_key = st->vol;
    }
    if (!ov_valid || key != ov_key) {
        build_overlay(st);
        ov_key = key;
        ov_status_key = skey;
        ov_text_key = hash_str(5381, st->status);
        ov_valid = 1;
        full = 1;
    } else if (skey != ov_status_key) {
        /* only the status line or the seek bar changed: redraw that band too
           (the seek bar and volume aren't in the overlay: the text is) */
        unsigned long tkey = hash_str(5381, st->status);
        if (tkey != ov_text_key) {
            band_parts |= 1;
            if (!status_only(st)) build_overlay(st);
        }
        ov_text_key = tkey;
        ov_status_key = skey;
        band = 1;
    }
    last_pb_pos = st->pb_pos;
    st->dirty2_w = st->dirty2_h = 0;
    st->nrects = 0;
    if (st->vis_off || st->mode >= 3) cs_valid = 0;

    /* the decoder figures changed: into the overlay, and the area under them
       redrawn (cells and tiles there too) */
    if (!full) perf_update(st, px, &prect);
    if (!full) title_update(st, px, &trect);

    /* the LED wall on its own: only the cells that changed (each with the
       overlay put back on it) */
    if (!full && !st->vis_off && st->mode < 3 && cellmask && cs_valid) {
        int gy1 = st->gy0 + st->rows * st->pitch;
        {
            int ok;
            out.px = px; out.w = st->w; out.h = st->h;
            led_compose = 1;
            ok = draw_leds(&out, st, 1);
            led_compose = 0;
            if (ok) {
                st->dirty_x = st->dirty_y = st->dirty_w = st->dirty_h = 0;
                goto status_band;
            }
            /* too many pieces: send the whole wall */
            x0 = st->gx0; y0 = st->gy0; x1 = st->gx0 + st->cols * st->pitch; y1 = gy1;
            if (x0 < 0) x0 = 0;
            if (y0 < 0) y0 = 0;
            if (x1 > st->w) x1 = st->w;
            if (y1 > st->h) y1 = st->h;
            if (x1 < x0) x1 = x0;
            if (y1 < y0) y1 = y0;
            st->dirty_x = x0; st->dirty_y = y0; st->dirty_w = x1 - x0; st->dirty_h = y1 - y0;
            goto status_band;
        }
    }

    /* a visualiser style: only the tiles this frame or the last one drew on,
       when nothing of the overlay lies over the visualiser */
    if (!full && !st->vis_off && st->mode >= 3 && st->viz && tiles_frame(st, px))
        goto status_band;
    tl_valid = 0;

    if (full) { x0 = 0; y0 = 0; x1 = st->w; y1 = st->h; }
    else if (st->vis_off) { x0 = y0 = x1 = y1 = 0; }
    else {
        x0 = st->dyn_x; y0 = st->dyn_y; x1 = st->dyn_x + st->dyn_w; y1 = st->dyn_y + st->dyn_h;
        if (x0 < 0) x0 = 0;
        if (y0 < 0) y0 = 0;
        if (x1 > st->w) x1 = st->w;
        if (y1 > st->h) y1 = st->h;
        if (x1 < x0) x1 = x0;               /* wholly past the buffer's edge */
        if (y1 < y0) y1 = y0;
    }
    out.px = px; out.w = st->w; out.h = st->h;
    /* the LED wall redraws every one of its cells, and nothing else in the
       area changes, so a partial frame needs no background copy */
    if (full || st->vis_off || st->mode >= 3 || ov_on_wall(st))
        for (y = y0; y < y1; y++)
            memcpy(px + y * st->w + x0, bg.px + y * st->w + x0, (size_t)(x1 - x0) * 4);
    if (!st->vis_off) {
        /* shapes are clipped to the buffer, not to the region: anything that
           lands outside it is never sent and is wiped by the next full frame */
        if (st->mode >= 3 && st->viz) draw_viz(&out, st);
        else draw_leds(&out, st, 0);
    }
    if (full) { draw_progress(&out, st); draw_volume(&out, st); }
    rg_over_rect(&out, &ov, ov_x0, ov_x1, x0, y0, x1, y1);
    st->dirty_x = x0; st->dirty_y = y0; st->dirty_w = x1 - x0; st->dirty_h = y1 - y0;
    st->nrects = 0;

status_band:
    if (band && !full) {
        /* only the parts that changed: the status text, the seek bar (its
           knob reaches pb_t * 1.9 past the bar's ends), the volume */
        int bx0 = st->w, by0 = st->h, bx1 = 0, by1 = 0, kr = st->pb_t * 2 + 2;
        if (band_parts & 1) {
            int tx0 = (st->status_x ? st->status_x : st->text_x) - 3;
            int ty0 = st->status_y - st->status_px / 4 - 2, ty1 = st->status_y + st->status_px * 26 / 10 + 2;  /* two lines */
            if (tx0 < bx0) bx0 = tx0;
            if (ty0 < by0) by0 = ty0;
            bx1 = st->w;
            if (ty1 > by1) by1 = ty1;
        }
        if ((band_parts & 2) && st->pb_x1 > st->pb_x0) {
            if (st->pb_x0 - kr - 1 < bx0) bx0 = st->pb_x0 - kr - 1;
            if (st->pb_x1 + kr + 2 > bx1) bx1 = st->pb_x1 + kr + 2;
            if (st->pb_y - kr - 1 < by0) by0 = st->pb_y - kr - 1;
            if (st->pb_y + kr + 2 > by1) by1 = st->pb_y + kr + 2;
        }
        if ((band_parts & 4) && st->vol_x1 > st->vol_x0) {
            int vr = st->vol_r > kr ? st->vol_r : kr;
            if (st->vol_icon_x - st->vol_r - 2 < bx0) bx0 = st->vol_icon_x - st->vol_r - 2;
            if (st->vol_x1 + kr + 2 > bx1) bx1 = st->vol_x1 + kr + 2;
            if (st->vol_y - vr - 2 < by0) by0 = st->vol_y - vr - 2;
            if (st->vol_y + vr + 3 > by1) by1 = st->vol_y + vr + 3;
            /* and the text under it */
            if (st->vol_y + vol_text_dy(st) + VOL_PX(st) * 13 / 10 + 2 > by1)
                by1 = st->vol_y + vol_text_dy(st) + VOL_PX(st) * 13 / 10 + 2;
        }
        if (bx0 < 0) bx0 = 0;
        if (by0 < 0) by0 = 0;
        if (bx1 > st->w) bx1 = st->w;
        if (by1 > st->h) by1 = st->h;
        if (st->dirty_w && by0 < y1 && by1 > y0) by0 = y1 > by0 ? y1 : by0;     /* don't overlap the first rect */
        if (bx1 > bx0 && by1 > by0) {
            for (y = by0; y < by1; y++)
                memcpy(px + y * st->w + bx0, bg.px + y * st->w + bx0, (size_t)(bx1 - bx0) * 4);
            /* drawn only inside the restored area */
            out.cx0 = bx0; out.cy0 = by0; out.cx1 = bx1; out.cy1 = by1;
            draw_progress(&out, st);
            draw_volume(&out, st);
            out.cx1 = 0;
            rg_over_rect(&out, &ov, ov_x0, ov_x1, bx0, by0, bx1, by1);
            st->dirty2_x = bx0; st->dirty2_y = by0; st->dirty2_w = bx1 - bx0; st->dirty2_h = by1 - by0;
        }
    }
    /* the figures' box and the sliding title's, when they changed this frame */
    if (trect.w > 0) add_rect(st, trect.x, trect.y, trect.w, trect.h);
    if (prect.w > 0) {
        if (st->nrects < HQ_MAX_RECTS) st->nrects++;
        else {                                  /* full: send a bigger last one */
            int k = HQ_MAX_RECTS - 1, ux0 = st->rects[k].x, uy0 = st->rects[k].y;
            int ux1 = ux0 + st->rects[k].w, uy1 = uy0 + st->rects[k].h;
            int px1 = prect.x + prect.w, py1 = prect.y + prect.h;
            prect.x = prect.x < ux0 ? prect.x : ux0; prect.y = prect.y < uy0 ? prect.y : uy0;
            prect.w = (px1 > ux1 ? px1 : ux1) - prect.x; prect.h = (py1 > uy1 ? py1 : uy1) - prect.y;
        }
        st->rects[st->nrects - 1].x = prect.x; st->rects[st->nrects - 1].y = prect.y;
        st->rects[st->nrects - 1].w = prect.w; st->rects[st->nrects - 1].h = prect.h;
    }
    return 1;
}
