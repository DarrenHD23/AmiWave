/*
 * AmiWave desktop: the window. The AmiWave look (hqrender.c) or a Winamp
 * skin (skinwin.c) in an SDL window, a right-click menu, a list window
 * for the playlist, the radio directory and favourites, prefs.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "aw.h"
#include "hqrender.h"
#include "rgbgfx.h"
#include "vis.h"
#include "viz.h"
#include "skin.h"
#include "skinwin.h"
#include "fontdata.h"
#ifdef __APPLE__
#include <TargetConditionals.h>
#endif
#if defined(__ANDROID__) || (defined(__APPLE__) && TARGET_OS_IPHONE) || defined(AW_FAKE_MOBILE)
#define AW_MOBILE 1
#endif
#if defined(__APPLE__) && TARGET_OS_IPHONE
#define AW_IOS 1
#endif

/* native file dialogs (dfiles.c / dmac.m): calls add() for each chosen file */
int aw_choose_files(void (*add)(const char *utf8_path));

/* ---- themes and equaliser presets (as src/main.c, src/mhi.c) ---------- */

struct Theme { const char *name; unsigned char grad[5][3]; unsigned char peak[3]; unsigned char bg[3][3]; };
static const struct Theme themes[] = {
    { "Sunset", { {0x4c,0xd4,0xea}, {0x55,0x78,0xea}, {0x96,0x4e,0xe2}, {0xdc,0x4a,0xcc}, {0xff,0x48,0x98} },
      {0xff,0xdc,0xcc}, { {0x0c,0x0e,0x1c}, {0x2c,0x12,0x2c}, {0x9a,0x2c,0x22} } },
    { "Ocean", { {0xb0,0xff,0xec}, {0x30,0xd8,0xd0}, {0x18,0x98,0xd8}, {0x18,0x58,0xc8}, {0x28,0x2c,0xa8} },
      {0xff,0xff,0xff}, { {0x04,0x0a,0x18}, {0x06,0x1c,0x30}, {0x0c,0x40,0x5c} } },
    { "Fire", { {0xff,0xf4,0x80}, {0xff,0xc0,0x30}, {0xff,0x78,0x18}, {0xe0,0x30,0x20}, {0x90,0x10,0x30} },
      {0xff,0xff,0xe0}, { {0x10,0x06,0x06}, {0x28,0x0c,0x08}, {0x5a,0x1c,0x0a} } },
    { "Amiga", { {0xff,0xff,0xff}, {0xff,0xaa,0x22}, {0xff,0x88,0x00}, {0x33,0x77,0xcc}, {0x00,0x55,0xaa} },
      {0xff,0xff,0xff}, { {0x00,0x0c,0x22}, {0x00,0x22,0x55}, {0x00,0x44,0x88} } },
};
#define NTHEMES 4

#define NEQ 6
static const signed char eq_preset[NEQ][10] = {
    { 0, 0, 0, 0, 0, 0, 0, 0, 0, 0 }, { 6, 5, 4, 2, 0, 0, 0, 0, 0, 0 }, { 0, 0, 0, 0, 0, 0, 2, 4, 5, 6 },
    { 6, 4, 2, 0, -1, -1, 0, 2, 4, 5 }, { -2, -2, -1, 0, 2, 3, 3, 2, 0, -1 }, { 4, 3, 1, -1, -2, -1, 1, 3, 4, 4 },
};
static const char *const eq_name[NEQ] = { "Flat", "Bass boost", "Treble boost", "Loudness", "Vocal", "Rock" };

enum { B_CLOSE, B_PREV, B_PLAY, B_NEXT, B_STAR, B_MODE, B_THEME, B_LIST, B_SHUF, B_REP, NBUTTONS };
enum { MODE_SPECTRUM, MODE_MIRROR, MODE_SCOPE, MODE_BB, NMODES = MODE_BB + VIZ_STYLES - 1 };
#define IS_BB(m)  ((m) >= MODE_BB)
#define BB_STYLE(m) ((m) - MODE_BB + 1)

/* ---- the app's settings and lists --------------------------------------- */

struct PlItem { char loc[1024]; char name[AW_STR]; };
struct PlList { struct PlItem *it; int n, cap; };

static struct {
    int theme, mode, visoff, volume, shuffle, repeat, title_move;
    char skin[256];
    int skin_half, skin_eq, skin_pl, skin_smooth;
    int eq_on, eq_p;
    signed char eq_band[10];
    int eq_pre;
    int cur;
    int x, y, w, h;
    int lx, ly, lw, lh;         /* the list window */
} app;

static struct PlList pl, favs;

static void pl_add(struct PlList *l, const char *loc, const char *name)
{
    if (l->n == l->cap) {
        int c = l->cap ? l->cap * 2 : 64;
        struct PlItem *p = realloc(l->it, (size_t)c * sizeof(*p));
        if (!p) return;
        l->it = p;
        l->cap = c;
    }
    aw_strlcpy(l->it[l->n].loc, loc, sizeof(l->it[0].loc));
    if (name && name[0]) aw_strlcpy(l->it[l->n].name, name, sizeof(l->it[0].name));
    else {
        const char *d = aw_display_name(loc);
        if (aw_looks_utf8((const unsigned char *)d, (long)strlen(d)))
            aw_utf8_to_latin1(l->it[l->n].name, (const unsigned char *)d, (long)strlen(d), sizeof(l->it[0].name));
        else aw_strlcpy(l->it[l->n].name, d, sizeof(l->it[0].name));
    }
    l->n++;
}

static void pl_remove(struct PlList *l, int i)
{
    if (i < 0 || i >= l->n) return;
    memmove(l->it + i, l->it + i + 1, (size_t)(l->n - i - 1) * sizeof(*l->it));
    l->n--;
}

static int pl_find(const struct PlList *l, const char *loc)
{
    int i;
    for (i = 0; i < l->n; i++) if (!strcmp(l->it[i].loc, loc)) return i;
    return -1;
}

/* ---- files ------------------------------------------------------------- */

static char pref_dir[1024], base_dir[1024];

const char *aw_pref_dir(void)
{
    if (!pref_dir[0]) {
        char *p = SDL_GetPrefPath("AmiWave", "AmiWave");
        aw_strlcpy(pref_dir, p ? p : "", sizeof(pref_dir));
        SDL_free(p);
    }
    return pref_dir;
}

const char *aw_base_dir(void)
{
    if (!base_dir[0]) {
        char *p = SDL_GetBasePath();
        aw_strlcpy(base_dir, p ? p : "", sizeof(base_dir));
        SDL_free(p);
    }
    return base_dir;
}

static void path_in(char *out, long size, const char *dir, const char *name)
{
    snprintf(out, (size_t)size, "%s%s", dir, name);
}

static void list_save(const struct PlList *l, const char *file)
{
    char path[1200];
    SDL_RWops *f;
    int i;
    path_in(path, sizeof(path), aw_pref_dir(), file);
    f = SDL_RWFromFile(path, "wb");
    if (!f) return;
    SDL_RWwrite(f, "#EXTM3U\n", 1, 8);
    for (i = 0; i < l->n; i++) {
        char nm[AW_STR * 2], line[AW_STR * 2 + 1100];
        aw_latin1_to_utf8(nm, l->it[i].name, sizeof(nm));
        snprintf(line, sizeof(line), "#EXTINF:-1,%s\n%s\n", nm, l->it[i].loc);
        SDL_RWwrite(f, line, 1, strlen(line));
    }
    SDL_RWclose(f);
}

static char *read_all(const char *path, long *len)
{
    SDL_RWops *f = SDL_RWFromFile(path, "rb");
    Sint64 n;
    char *b;
    if (!f) return NULL;
    n = SDL_RWsize(f);
    if (n < 0 || n > 64 * 1024 * 1024) { SDL_RWclose(f); return NULL; }
    b = malloc((size_t)n + 1);
    if (b && SDL_RWread(f, b, 1, (size_t)n) != (size_t)n) { free(b); b = NULL; }
    SDL_RWclose(f);
    if (b) { b[n] = 0; if (len) *len = (long)n; }
    return b;
}

static void list_load(struct PlList *l, const char *file)
{
    char path[1200], name[AW_STR] = "";
    char *b, *p;
    path_in(path, sizeof(path), aw_pref_dir(), file);
    b = read_all(path, NULL);
    if (!b) return;
    for (p = strtok(b, "\r\n"); p; p = strtok(NULL, "\r\n")) {
        if (!strncmp(p, "#EXTINF:", 8)) {
            const char *c = strchr(p, ',');
            if (c) aw_utf8_to_latin1(name, (const unsigned char *)c + 1, (long)strlen(c + 1), sizeof(name));
        } else if (p[0] && p[0] != '#') {
            pl_add(l, p, name);
            name[0] = 0;
        }
    }
    free(b);
}

static void prefs_save(void)
{
    char path[1200], buf[2048];
    SDL_RWops *f;
    int i;
    path_in(path, sizeof(path), aw_pref_dir(), "prefs.txt");
    f = SDL_RWFromFile(path, "wb");
    if (!f) return;
    snprintf(buf, sizeof(buf),
             "theme=%d\nmode=%d\nvisoff=%d\nvolume=%d\nshuffle=%d\nrepeat=%d\ntitlemove=%d\n"
             "skin=%s\nskinhalf=%d\nskineq=%d\nskinpl=%d\nskinsmooth=%d\neqon=%d\neqp=%d\neqpre=%d\n"
             "cur=%d\nwin=%d %d %d %d\nlistwin=%d %d %d %d\neq=",
             app.theme, app.mode, app.visoff, app.volume, app.shuffle, app.repeat, app.title_move,
             app.skin, app.skin_half, app.skin_eq, app.skin_pl, app.skin_smooth, app.eq_on, app.eq_p, app.eq_pre,
             app.cur, app.x, app.y, app.w, app.h, app.lx, app.ly, app.lw, app.lh);
    for (i = 0; i < 10; i++) snprintf(buf + strlen(buf), sizeof(buf) - strlen(buf), "%d%s", app.eq_band[i], i < 9 ? " " : "\n");
    SDL_RWwrite(f, buf, 1, strlen(buf));
    SDL_RWclose(f);
    list_save(&pl, "playlist.m3u");
    list_save(&favs, "favourites.m3u");
}

static void prefs_load(void)
{
    char path[1200], *b, *p;
    app.theme = 0; app.mode = MODE_SPECTRUM; app.volume = 48; app.title_move = 1;
    app.skin_half = 4; app.skin_eq = 1; app.skin_pl = 1; app.skin_smooth = 1;
    app.cur = -1; app.x = app.y = -1; app.w = 520; app.h = 270;
    app.lx = app.ly = -1; app.lw = 420; app.lh = 480;
    path_in(path, sizeof(path), aw_pref_dir(), "prefs.txt");
    b = read_all(path, NULL);
    if (b) {
        for (p = strtok(b, "\r\n"); p; p = strtok(NULL, "\r\n")) {
            char *v = strchr(p, '=');
            if (!v) continue;
            *v++ = 0;
            if (!strcmp(p, "theme")) app.theme = atoi(v) % NTHEMES;
            else if (!strcmp(p, "mode")) app.mode = atoi(v);
            else if (!strcmp(p, "visoff")) app.visoff = atoi(v);
            else if (!strcmp(p, "volume")) app.volume = atoi(v);
            else if (!strcmp(p, "shuffle")) app.shuffle = atoi(v);
            else if (!strcmp(p, "repeat")) app.repeat = atoi(v);
            else if (!strcmp(p, "titlemove")) app.title_move = atoi(v);
            else if (!strcmp(p, "skin")) aw_strlcpy(app.skin, v, sizeof(app.skin));
            else if (!strcmp(p, "skinhalf")) app.skin_half = atoi(v);
            else if (!strcmp(p, "skineq")) app.skin_eq = atoi(v);
            else if (!strcmp(p, "skinpl")) app.skin_pl = atoi(v);
            else if (!strcmp(p, "skinsmooth")) app.skin_smooth = atoi(v);
            else if (!strcmp(p, "eqon")) app.eq_on = atoi(v);
            else if (!strcmp(p, "eqp")) app.eq_p = atoi(v);
            else if (!strcmp(p, "eqpre")) app.eq_pre = atoi(v);
            else if (!strcmp(p, "cur")) app.cur = atoi(v);
            else if (!strcmp(p, "win")) sscanf(v, "%d %d %d %d", &app.x, &app.y, &app.w, &app.h);
            else if (!strcmp(p, "listwin")) sscanf(v, "%d %d %d %d", &app.lx, &app.ly, &app.lw, &app.lh);
            else if (!strcmp(p, "eq")) {
                int i, k[10] = { 0 };
                sscanf(v, "%d %d %d %d %d %d %d %d %d %d", k, k + 1, k + 2, k + 3, k + 4, k + 5, k + 6, k + 7, k + 8, k + 9);
                for (i = 0; i < 10; i++) app.eq_band[i] = (signed char)(k[i] < -12 ? -12 : k[i] > 12 ? 12 : k[i]);
            }
        }
        free(b);
    }
    if (app.mode < 0 || app.mode >= NMODES) app.mode = 0;
    if (app.volume < 0 || app.volume > 64) app.volume = 48;
    if (app.skin_half < 2 || app.skin_half > 4) app.skin_half = 2;
    if (app.eq_p < 0 || app.eq_p >= NEQ) app.eq_p = 0;
    if (app.w < 300) app.w = 300;
    if (app.h < 150) app.h = 150;
    list_load(&pl, "playlist.m3u");
    list_load(&favs, "favourites.m3u");
    if (app.cur >= pl.n) app.cur = pl.n - 1;
}

/* ---- the main window ----------------------------------------------------- */

static SDL_Window *win;
static SDL_Renderer *ren;
static SDL_Texture *tex;
static int tex_w, tex_h;
static uint32_t *fb;
static long fb_size;
static int quit;
static unsigned long tick;              /* 25 a second */
static int hq_force_full = 1;

struct Btn { int cx, cy, r; };
static struct {
    int w, h;
    int gx0, gy0, gx1, gy1, cols, rows, pitch, cell;
    struct Btn btn[NBUTTONS];
    int vx, vy, vw, vh;
    int pb_x0, pb_x1, pb_y, pb_t;
    int status_x, status_y, status_w, status_px;
    int vol_x0, vol_x1, vol_icon_x, vol_r;
    int text_x, title_y, title_px, artist_y, artist_px;
} lay;

static struct VisState vis;
static struct Viz viz;
static unsigned long viz_ms;
static short vis_window[VIS_SAMPLES];
static struct DPlayerState ps;
static char note[160];                  /* a short message for a few seconds */
static unsigned long note_until;
static int seeking, seek_pm, seek_show, vol_drag, pressed = -1, hover_press = -1, vol_before_mute = 48;
static float px_scale = 1;              /* window points to pixels (HiDPI) */
static float ui_scale = 1;              /* menus and lists: pixels per point */
/* everything is put together in one picture the size of the window's
   pixels: the player (or the skin), the list panel on phones, the menu */
static uint32_t *scr;
static long scr_size;
static int scr_w, scr_h;
static SDL_Rect main_dst, panel_dst, sk_dst;
static int panel_on;
static int in_background;

static void set_note(const char *s)
{
    aw_strlcpy(note, s, sizeof(note));
    note_until = tick + 75;
}

static void setup_vis(void)
{
    extern int skin_mode_on(void);
    if (skin_mode_on() || IS_BB(app.mode)) vis_setup(&vis, VIZ_BANDS, 64);
    else vis_setup(&vis, lay.cols, lay.rows);
}

/* Layout as AmiWave's standard window (src/main.c do_layout) */
static void do_layout(int w, int h)
{
    int gh, gw, m, ir, sp, r, cy, right, i;
    lay.w = w;
    lay.h = h;
    m = w * 4 / 100;
    ir = h * 55 / 1000;
    sp = h * 14 / 100;
    right = w - m - ir;
    lay.btn[B_CLOSE].cx = -10000; lay.btn[B_CLOSE].cy = 0; lay.btn[B_CLOSE].r = 0;
    for (i = B_LIST; i >= B_STAR; i--) {
        lay.btn[i].cx = right - (B_LIST - i) * sp;
        lay.btn[i].cy = h * 11 / 100;
        lay.btn[i].r = ir;
    }
    lay.text_x = m;
    lay.title_y = h * 4 / 100;
    lay.title_px = h * 73 / 1000;
    lay.artist_px = h * 58 / 1000;
    lay.artist_y = lay.title_y + lay.title_px * 108 / 100;
    lay.vx = m;
    lay.vy = h * 30 / 100;
    lay.vw = w - 2 * m;
    lay.vh = h * 64 / 100 - lay.vy;
    lay.gx0 = lay.vx; lay.gx1 = lay.vx + lay.vw;
    lay.gy0 = lay.vy; lay.gy1 = lay.vy + lay.vh;
    gh = lay.gy1 - lay.gy0;
    gw = lay.gx1 - lay.gx0;
    lay.pitch = gh / 10;
    if (lay.pitch < 4) lay.pitch = 4;
    lay.rows = gh / lay.pitch;
    lay.cols = gw / lay.pitch;
    if (lay.cols > VIS_MAX_BARS) {
        lay.cols = VIS_MAX_BARS;
        lay.pitch = gw / lay.cols;
        lay.rows = gh / lay.pitch;
        if (lay.rows < 4) { lay.rows = 4; lay.pitch = gh / 4 < 4 ? 4 : gh / 4; }
    }
    lay.cell = lay.pitch - (lay.pitch / 5 < 1 ? 1 : lay.pitch / 5);
    lay.gx0 += (gw - lay.cols * lay.pitch) / 2;
    lay.gy0 = lay.gy1 - lay.rows * lay.pitch;
    right = w - m;
    lay.vol_r = h * 4 / 100 < 5 ? 5 : h * 4 / 100;
    lay.vol_x1 = right;
    lay.vol_x0 = right - (w * 20 / 100 > h * 45 / 100 ? h * 45 / 100 : w * 20 / 100);
    lay.vol_icon_x = lay.vol_x0 - lay.vol_r * 2 - h * 2 / 100;
    lay.pb_x0 = m;
    lay.pb_x1 = lay.vol_icon_x - lay.vol_r - h * 5 / 100;
    lay.pb_y = h * 690 / 1000;
    lay.pb_t = h / 70 < 3 ? 3 : h / 70;
    r = h * 55 / 1000;
    cy = h * 785 / 1000;
    lay.btn[B_PLAY].cx = w / 2;                lay.btn[B_PLAY].cy = cy; lay.btn[B_PLAY].r = r;
    lay.btn[B_PREV].cx = w / 2 - r * 23 / 10;  lay.btn[B_PREV].cy = cy; lay.btn[B_PREV].r = r;
    lay.btn[B_NEXT].cx = w / 2 + r * 23 / 10;  lay.btn[B_NEXT].cy = cy; lay.btn[B_NEXT].r = r;
    lay.btn[B_SHUF].r = lay.btn[B_REP].r = r * 8 / 10;
    lay.btn[B_SHUF].cx = m + r * 8 / 10;       lay.btn[B_SHUF].cy = cy;
    lay.btn[B_REP].cx = m + r * 8 / 10 * 3 + r / 3; lay.btn[B_REP].cy = cy;
    lay.status_x = m;
    lay.status_px = h * 6 / 100;
    lay.status_y = h * 865 / 1000;
    lay.status_w = w - 2 * m;
    setup_vis();
    hq_force_full = 1;
}

static int hit(int x, int y)
{
    int i;
    for (i = 0; i < NBUTTONS; i++) {
        long dx = x - lay.btn[i].cx, dy = y - lay.btn[i].cy, r = lay.btn[i].r + 2;
        if (lay.btn[i].r > 0 && dx * dx + dy * dy <= r * r) return i;
    }
    return -1;
}

static int progress_pos(void)
{
    if (ps.stream) return -2;
    if (seeking || seek_show > 0) return seek_pm;
    if (!ps.duration_ms || (ps.state != PS_PLAYING && ps.state != PS_PAUSED)) return -1;
    return (int)((unsigned long long)ps.elapsed_ms * 1000 / ps.duration_ms);
}

static void fmt_time(char *b, unsigned long ms)
{
    unsigned long s = ms / 1000;
    if (s >= 3600) sprintf(b, "%lu:%02lu:%02lu", s / 3600, s / 60 % 60, s % 60);
    else sprintf(b, "%lu:%02lu", s / 60, s % 60);
}

static unsigned long fps, fps_count, fps_t;

static void build_texts(const char **title, const char **artist, char *status, char *perf)
{
    static char t[AW_STR], a[AW_STR];
    const char *name = app.cur >= 0 && app.cur < pl.n ? pl.it[app.cur].name : "";
    aw_strlcpy(t, ps.title[0] ? ps.title : name[0] ? name : "AmiWave", sizeof(t));
    aw_strlcpy(a, ps.artist, sizeof(a));
    *title = t;
    *artist = a;
    if (ps.state == PS_ERROR || ps.message[0]) *artist = ps.message;
    else if (!ps.title[0] && !ps.artist[0] && ps.state == PS_STOPPED && !name[0])
#ifdef AW_MOBILE
        *artist = pl.n ? "Press play" : "Hold a finger on the screen for the menu";
#else
        *artist = pl.n ? "Press play" : "Right-click for the menu, or drop MP3s here";
#endif
    status[0] = 0;
    perf[0] = 0;
    if (note[0] && tick < note_until) { aw_strlcpy(status, note, 160); }
    else if (ps.state == PS_PLAYING || ps.state == PS_PAUSED) {
        char e[16], d[16];
        sprintf(status, "%lu fps   ", fps);
        if (ps.stream) { fmt_time(e, ps.elapsed_ms); sprintf(status + strlen(status), "LIVE  %s", e); }
        else if (ps.duration_ms) {
            fmt_time(e, (seeking || seek_show > 0) ? ps.duration_ms * (unsigned long)seek_pm / 1000 : ps.elapsed_ms);
            fmt_time(d, ps.duration_ms);
            sprintf(status + strlen(status), "%s / %s", e, d);
        } else { fmt_time(e, ps.elapsed_ms); strcat(status, e); }
        if (ps.bitrate) sprintf(status + strlen(status), "   %lu kbps", ps.bitrate);
        if (ps.rate) sprintf(status + strlen(status), "   %lu.%lu kHz", ps.rate / 1000, ps.rate % 1000 / 100);
        sprintf(perf, "Decoding %d%%", ps.dec_pct);
        if (ps.stream) sprintf(perf + strlen(perf), "\nStream buffer %ld KB", ps.net_kb);
    } else if (ps.state == PS_CONNECTING) strcpy(status, "Connecting...");
    else if (ps.state == PS_BUFFERING) strcpy(status, "Buffering...");
    else if (pl.n) sprintf(status, "%d in the playlist", pl.n);
}

static int fav_now(void)
{
    return app.cur >= 0 && app.cur < pl.n && pl_find(&favs, pl.it[app.cur].loc) >= 0;
}

static int mode_icon(void)
{
    if (app.mode == MODE_MIRROR || app.mode == MODE_BB + 1) return 1;
    if (app.mode == MODE_SCOPE || app.mode == MODE_BB + 5) return 2;
    return 0;
}

static int ensure_fb(int w, int h)
{
    long need = (long)w * h * 4;
    if (need > fb_size) {
        free(fb);
        fb = malloc((size_t)need);
        fb_size = fb ? need : 0;
        hq_force_full = 1;
    }
    return fb != NULL;
}

static int ensure_scr(int w, int h)
{
    long need = (long)w * h * 4;
    if (need > scr_size) {
        free(scr);
        scr = malloc((size_t)need);
        scr_size = scr ? need : 0;
    }
    if (!scr) return 0;
    scr_w = w;
    scr_h = h;
    if (!tex || tex_w != w || tex_h != h) {
        if (tex) SDL_DestroyTexture(tex);
        tex = SDL_CreateTexture(ren, SDL_PIXELFORMAT_ARGB8888, SDL_TEXTUREACCESS_STREAMING, w, h);
        tex_w = w;
        tex_h = h;
    }
    return tex != NULL;
}

/* src (sw x sh) into the screen at d, scaled (nearest pixel) */
static void blit_scaled(const uint32_t *src, int sw, int sh, const SDL_Rect *d)
{
    int x, y;
    if (d->w <= 0 || d->h <= 0) return;
    if (d->w == sw && d->h == sh) {
        for (y = 0; y < sh; y++) {
            int dy = d->y + y;
            if (dy < 0 || dy >= scr_h) continue;
            memcpy(scr + (long)dy * scr_w + d->x, src + (long)y * sw, (size_t)sw * 4);
        }
        return;
    }
    {
        static int *xmap;
        static int xmap_n;
        if (xmap_n < d->w) { free(xmap); xmap = malloc(sizeof(int) * (size_t)d->w); xmap_n = xmap ? d->w : 0; }
        if (!xmap) return;
        for (x = 0; x < d->w; x++) xmap[x] = (int)((long)x * sw / d->w);
        for (y = 0; y < d->h; y++) {
            int dy = d->y + y;
            const uint32_t *s = src + (long)((long)y * sh / d->h) * sw;
            uint32_t *o;
            if (dy < 0 || dy >= scr_h) continue;
            o = scr + (long)dy * scr_w + d->x;
            for (x = 0; x < d->w; x++) o[x] = s[xmap[x]];
        }
    }
}

static void fill_scr(uint32_t c)
{
    long i, n = (long)scr_w * scr_h;
    for (i = 0; i < n; i++) scr[i] = c;
}

static void draw_overlays(struct RBuf *b);

static void render_hq(void)
{
    static int lit[VIS_MAX_BARS], pk[VIS_MAX_BARS];
    static char status[320], perf[200];
    struct HQState st;
    const char *title, *artist;
    int i;
    if (!ensure_fb(lay.w, lay.h)) return;
    memset(&st, 0, sizeof(st));
    st.w = lay.w; st.h = lay.h;
    st.borderless = 0;
    st.grad = themes[app.theme].grad;
    st.peak = themes[app.theme].peak;
    st.bg = themes[app.theme].bg;
    st.gx0 = lay.gx0; st.gy0 = lay.gy0; st.cols = lay.cols; st.rows = lay.rows;
    st.pitch = lay.pitch; st.cell = lay.cell;
    st.mode = app.mode;
    for (i = 0; i < lay.cols && i < VIS_MAX_BARS; i++) { lit[i] = vis_bar_rows(&vis, i); pk[i] = vis_peak_row(&vis, i); }
    st.lit = lit; st.peakrow = pk; st.scope = vis_window;
    st.viz = &viz;
    st.viz_style = IS_BB(app.mode) ? BB_STYLE(app.mode) : 0;
    st.vx = lay.vx; st.vy = lay.vy; st.vw = lay.vw; st.vh = lay.vh;
    st.pb_x0 = lay.pb_x0; st.pb_x1 = lay.pb_x1; st.pb_y = lay.pb_y; st.pb_t = lay.pb_t;
    st.pb_pos = progress_pos();
    st.vol_x0 = lay.vol_x0; st.vol_x1 = lay.vol_x1; st.vol_y = lay.pb_y;
    st.vol_icon_x = lay.vol_icon_x; st.vol_r = lay.vol_r; st.vol = app.volume;
    st.vis_off = app.visoff;
    st.dyn_x = lay.vx; st.dyn_y = lay.vy; st.dyn_w = lay.vw; st.dyn_h = lay.vh;
    st.force_full = 1;              /* the overlays are drawn over it every frame */
    hq_force_full = 0;
    build_texts(&title, &artist, status, perf);
    st.paused = ps.state == PS_PAUSED;
    st.title = title; st.artist = artist; st.status = status;
    st.title_alt = app.title_move && (SDL_GetTicks() / 1000) % 10 >= 6;
    st.title_scroll = app.title_move;
    st.title_ms = SDL_GetTicks();
    st.perf = perf;
    st.perf_px = lay.h * 56 / 1000;
    st.perf_x = lay.vx + lay.vw;
    st.perf_y = lay.btn[B_LIST].cy + lay.btn[B_LIST].r + lay.h * 5 / 1000;
    st.perf_maxw = st.perf_x - (lay.btn[B_STAR].cx - lay.btn[B_STAR].r) + lay.h * 4 / 100;
    st.artist_is_error = ps.state == PS_ERROR;
    st.text_x = lay.text_x;
    st.title_px = lay.title_px; st.artist_px = lay.artist_px;
    st.title_y = lay.title_y; st.artist_y = lay.artist_y;
    st.status_x = lay.status_x; st.status_px = lay.status_px; st.status_y = lay.status_y;
    st.status_maxw = lay.status_w;
    st.text_maxw = lay.btn[B_STAR].cx - lay.btn[B_STAR].r - lay.text_x - lay.h / 20;
    st.artist_maxw = st.text_maxw;
    for (i = 0; i < NBUTTONS && i < HQB_N; i++) {
        st.btn[i].cx = lay.btn[i].cx; st.btn[i].cy = lay.btn[i].cy; st.btn[i].r = lay.btn[i].r;
        st.btn[i].pressed = (pressed == i && hover_press == i);
    }
    if (ps.state == PS_PLAYING && ps.stream) st.play_icon = HQI_STOP;
    else if (ps.state == PS_PLAYING || ps.state == PS_CONNECTING || ps.state == PS_BUFFERING) st.play_icon = HQI_PAUSE;
    else st.play_icon = HQI_PLAY;
    st.fav = fav_now();
    st.mode_icon = mode_icon();
    st.shuffle = app.shuffle;
    st.repeat = app.repeat;
    if (!hq_render(&st, fb)) return;
    blit_scaled(fb, lay.w, lay.h, &main_dst);
}

/* ---- Winamp skins -------------------------------------------------------- */

static struct Skin skin, skin_base;
static int skin_loaded, skin_mode;
static struct SkinWin skw;
static int sk_vis, sk_remaining, sk_top, sk_sel = -1, sk_btn, sk_drag, sk_dc_row = -1;
static unsigned long sk_dc_t;
static char sk_note[96];
static unsigned long sk_note_until;


#define MAX_SKINS 64
static char skin_list[MAX_SKINS][128];
static int nskins;

int skin_mode_on(void) { return skin_mode; }

static void skin_note(const char *s)
{
    aw_strlcpy(sk_note, s, sizeof(sk_note));
    sk_note_until = tick + 50;
}

int aw_list_dir(const char *dir, void (*found)(const char *name, int is_dir));

static void skin_found(const char *n, int is_dir)
{
    long l = (long)strlen(n);
    int i;
    if (nskins >= MAX_SKINS || n[0] == '.' || l >= 120) return;
    if (!is_dir && !(l > 4 && (!aw_strnicmp(n + l - 4, ".wsz", 4) || !aw_strnicmp(n + l - 4, ".zip", 4)))) return;
    for (i = 0; i < nskins; i++) if (!strcmp(skin_list[i], n)) return;
    aw_strlcpy(skin_list[nskins++], n, sizeof(skin_list[0]));
}

static void skin_scan_dir(const char *dir) { aw_list_dir(dir, skin_found); }

static void skin_scan(void)
{
    char d[1200];
    int i, j;
    nskins = 0;
#ifdef __ANDROID__
    {   /* inside the APK (assets/skins), where no folder can be listed */
        static const char *const builtin[] = { "Classic Amiga.wsz", "Dark.wsz", "Graphite.wsz", "LCD.wsz", "Modern.wsz", "Neon.wsz" };
        int k;
        for (k = 0; k < 6; k++) skin_found(builtin[k], 0);
    }
#endif
    path_in(d, sizeof(d), aw_base_dir(), "skins");
    skin_scan_dir(d);
    path_in(d, sizeof(d), aw_pref_dir(), "skins");
    skin_scan_dir(d);
    for (i = 1; i < nskins; i++)            /* sorted */
        for (j = i; j > 0 && SDL_strcasecmp(skin_list[j - 1], skin_list[j]) > 0; j--) {
            char t[128];
            strcpy(t, skin_list[j]); strcpy(skin_list[j], skin_list[j - 1]); strcpy(skin_list[j - 1], t);
        }
}

struct DirCtx { char dir[1200]; };
static unsigned char *read_from_dir(void *ctx, const char *name, long *len)
{
    struct DirCtx *c = ctx;
    char p[1400];
    snprintf(p, sizeof(p), "%s/%s", c->dir, name);
    {
        unsigned char *b = (unsigned char *)read_all(p, len);
        if (b) return b;
    }
    /* any case: try lower case */
    {
        char lo[200];
        int i;
        for (i = 0; name[i] && i < 199; i++) lo[i] = (char)((name[i] >= 'A' && name[i] <= 'Z') ? name[i] + 32 : name[i]);
        lo[i] = 0;
        snprintf(p, sizeof(p), "%s/%s", c->dir, lo);
        return (unsigned char *)read_all(p, len);
    }
}

static int skin_load_named(struct Skin *s, const char *name, const struct Skin *base)
{
    char p[1200];
    int k;
    const char *dirs[2];
    dirs[0] = aw_base_dir();
    dirs[1] = aw_pref_dir();
    for (k = 0; k < 2; k++) {
        long len;
        char *z;
        snprintf(p, sizeof(p), "%sskins/%s", dirs[k], name);
        z = read_all(p, &len);
        if (z) {
            int ok = skin_load_zip(s, (unsigned char *)z, len, base);
            free(z);
            if (ok) return 1;
        } else {
            struct DirCtx c;
            aw_strlcpy(c.dir, p, sizeof(c.dir));
            if (skin_load_dir(s, read_from_dir, &c, base)) return 1;
        }
    }
    return 0;
}

static int skin_load(const char *name)
{
    if (skin_loaded) { skin_free(&skin); skin_loaded = 0; }
    if (!name[0]) return 0;
    skin_loaded = skin_load_named(&skin, name, NULL);
    if (!skin_loaded) {         /* missing pictures: Modern's stand in */
        if (!skin_base.loaded && !skin_load_named(&skin_base, "Modern.wsz", NULL)) return 0;
        skin_loaded = skin_load_named(&skin, name, &skin_base);
    }
    return skin_loaded;
}

static int skin_h(void) { return skinwin_height(app.skin_eq, app.skin_pl); }

static void apply_window_mode(void);

static void skin_resize(void)
{
    int w = SKW_SIZE(SKW_W, app.skin_half), h = SKW_SIZE(skin_h(), app.skin_half);
    skinwin_setup(&skw, &skin, app.skin_half, app.skin_eq, app.skin_pl);
#ifndef AW_MOBILE
    SDL_SetWindowSize(win, w, h);
#else
    (void)w; (void)h;
#endif
    scr_w = 0;
    hq_force_full = 1;
}

static const char *sk_pl_name(void *ctx, int i) { (void)ctx; return i >= 0 && i < pl.n ? pl.it[i].name : ""; }

static void skin_state(struct SkinState *s)
{
    static char title[AW_STR * 2 + 40], status[200];
    static int bars[19], peaks[19], scope[76];
    int i, rows = skinwin_pl_rows(&skw);
    memset(s, 0, sizeof(*s));
    s->state = ps.state == PS_PAUSED ? 2 : (ps.state == PS_PLAYING || ps.state == PS_CONNECTING || ps.state == PS_BUFFERING) ? 1 : 0;
    s->elapsed = (long)(ps.elapsed_ms / 1000);
    s->total = ps.stream ? 0 : (long)(ps.duration_ms / 1000);
    s->remaining = sk_remaining;
    if (sk_note[0] && tick < sk_note_until) s->title = sk_note;
    else {
        char *p = title;
        const char *t = ps.title[0] ? ps.title : (app.cur >= 0 && app.cur < pl.n) ? pl.it[app.cur].name : "AmiWave " AW_VERSION;
        if (app.cur >= 0) { sprintf(p, "%d. ", app.cur + 1); p += strlen(p); }
        if (ps.artist[0] && !strstr(t, ps.artist)) { strcpy(p, ps.artist); strcat(p, " - "); p += strlen(p); }
        strcpy(p, t);
        if (s->total) { p += strlen(p); sprintf(p, " (%ld:%02ld)", s->total / 60, s->total % 60); }
        if (ps.state == PS_ERROR && ps.message[0]) aw_strlcpy(title, ps.message, sizeof(title));
        s->title = title;
    }
    s->kbps = (int)ps.bitrate;
    s->khz = (int)((ps.rate + 500) / 1000);
    s->stereo = s->state ? 1 : -1;
    s->volume = app.volume * 100 / 64;
    if (!ps.stream && ps.seekable && ps.duration_ms)
        s->pos = (seeking || seek_show > 0) ? seek_pm : (int)((unsigned long long)ps.elapsed_ms * 1000 / ps.duration_ms);
    else s->pos = -1;
    if (s->pos > 1000) s->pos = 1000;
    s->shuffle = app.shuffle;
    s->repeat = app.repeat;
    s->show_eq = app.skin_eq;
    s->show_pl = app.skin_pl;
    s->eq_on = app.eq_on;
    for (i = 0; i < 10; i++) s->eq[i] = app.eq_band[i];
    s->pre = app.eq_pre;
    s->vis_mode = app.visoff ? 2 : sk_vis;
    s->viz = &viz;
    s->wave = vis_window;
    s->vis_frame = tick;
    for (i = 0; i < 19; i++) {
        int b = i * VIZ_BANDS / 19;
        long l = vis.level[b] >> 10, k = vis.peak[b] >> 10;
        bars[i] = l < 0 ? 0 : l > 16 ? 16 : (int)l;
        peaks[i] = k < 0 ? 0 : k > 16 ? 16 : (int)k;
    }
    for (i = 0; i < 76; i++) {
        long v = vis_window[i * VIS_SAMPLES / 76] / 2048;
        scope[i] = v < -8 ? -8 : v > 7 ? 7 : (int)v;
    }
    s->bars = bars; s->peaks = peaks; s->scope = scope;
    s->blink = ps.state != PS_PAUSED || (tick / 12) % 2 == 0;
    s->active = (SDL_GetWindowFlags(win) & SDL_WINDOW_INPUT_FOCUS) != 0;
    if (sk_top > pl.n - rows) sk_top = pl.n - rows;
    if (sk_top < 0) sk_top = 0;
    if (sk_sel >= pl.n) sk_sel = pl.n - 1;
    s->pl_count = pl.n;
    s->pl_cur = app.cur;
    s->pl_sel = sk_sel;
    s->pl_top = sk_top;
    s->pl_name = sk_pl_name;
    s->pl_total = -1;
    s->marquee_t = tick;
    if (note[0] && tick < note_until) aw_strlcpy(status, note, sizeof(status));
    else if (ps.state == PS_PLAYING || ps.state == PS_PAUSED)
        sprintf(status, "Decoding %d%%%s", ps.dec_pct, ps.stream ? "   stream" : "");
    else if (ps.state == PS_CONNECTING) strcpy(status, "Connecting...");
    else strcpy(status, "Right-click for the menu");
    s->status = status;
}

static int skin_w(void) { return SKW_SIZE(SKW_W, app.skin_half); }
static int skin_hh(void) { return SKW_SIZE(skin_h(), app.skin_half); }

/* where the skin goes: as big as fits in main_dst, the same shape */
static void skin_fit(void)
{
    int w = skin_w(), h = skin_hh();
    long dw = main_dst.w, dh = (long)main_dst.w * h / w;
    if (dh > main_dst.h) { dh = main_dst.h; dw = (long)main_dst.h * w / h; }
    sk_dst.w = (int)dw;
    sk_dst.h = (int)dh;
    sk_dst.x = main_dst.x + (main_dst.w - sk_dst.w) / 2;
    sk_dst.y = main_dst.y + (main_dst.h - sk_dst.h) / 2;
}

/* screen pixels to the skin's */
static void to_skin(int x, int y, int *sx, int *sy)
{
    *sx = sk_dst.w ? (int)((long)(x - sk_dst.x) * skin_w() / sk_dst.w) : x;
    *sy = sk_dst.h ? (int)((long)(y - sk_dst.y) * skin_hh() / sk_dst.h) : y;
}

static void render_skin(void)
{
    struct SkinState s;
    struct SkinRect r[SKW_MAX_RECTS];
    int w = skin_w(), h = skin_hh();
    if (!ensure_fb(w, h)) return;
    skin_state(&s);
    skinwin_draw(&skw, &s, fb, w, h, r, 1);
    skin_fit();
    blit_scaled(fb, w, h, &sk_dst);
}

/* the window is dragged by the skin's title bar */
static SDL_HitTestResult skin_hit_test(SDL_Window *w, const SDL_Point *p, void *ud)
{
    struct SkinState s;
    (void)w; (void)ud;
    int x, y;
    if (!skin_mode) return SDL_HITTEST_NORMAL;
    skin_state(&s);
    to_skin((int)(p->x * px_scale), (int)(p->y * px_scale), &x, &y);
    return skinwin_hit(&skw, &s, x, y) == SKH_DRAG ? SDL_HITTEST_DRAGGABLE : SDL_HITTEST_NORMAL;
}

/* ---- playing --------------------------------------------------------------- */

static void play_index(int i)
{
    if (i < 0 || i >= pl.n) return;
    app.cur = i;
    player_play(pl.it[i].loc);
    hq_force_full = 1;
}

static int random_track(void)
{
    if (pl.n <= 1) return 0;
    {
        int k = (int)(((unsigned)rand()) % (unsigned)(pl.n - 1));
        return k >= app.cur ? k + 1 : k;
    }
}

static void next_track(int dir)
{
    if (!pl.n) return;
    if (app.shuffle && dir > 0) { play_index(random_track()); return; }
    {
        int i = app.cur + dir;
        if (i >= pl.n) i = app.repeat ? 0 : pl.n - 1;
        if (i < 0) i = app.repeat ? pl.n - 1 : 0;
        play_index(i);
    }
}

static void play_pause(void)
{
    if (ps.state == PS_PLAYING && ps.stream) player_stop();
    else if (ps.state == PS_PLAYING) player_pause(1);
    else if (ps.state == PS_PAUSED) player_pause(0);
    else if (ps.state == PS_CONNECTING || ps.state == PS_BUFFERING) player_stop();
    else if (pl.n) play_index(app.cur < 0 ? 0 : app.cur);
}

static void set_volume(int v)
{
    app.volume = v < 0 ? 0 : v > 64 ? 64 : v;
    player_volume(app.volume);
}

static void eq_send(void) { player_eq(app.eq_on, app.eq_band, app.eq_pre); }

static void toggle_fav(void)
{
    int k;
    if (app.cur < 0 || app.cur >= pl.n) return;
    k = pl_find(&favs, pl.it[app.cur].loc);
    if (k >= 0) { pl_remove(&favs, k); set_note("Removed from the favourites"); }
    else { pl_add(&favs, pl.it[app.cur].loc, pl.it[app.cur].name); set_note("Added to the favourites"); }
    list_save(&favs, "favourites.m3u");
}

static void set_mode(int m)
{
    int was_bb = IS_BB(app.mode);
    char t[96];
    app.visoff = 0;
    app.mode = (m % NMODES + NMODES) % NMODES;
    if (was_bb != IS_BB(app.mode)) setup_vis();
    if (skin_mode) sk_vis = IS_BB(app.mode) ? SKV_STYLE + BB_STYLE(app.mode) - 1 : app.mode == MODE_SCOPE ? 1 : 0;
    snprintf(t, sizeof(t), "Visualiser: %s", IS_BB(app.mode) ? viz_style_names[BB_STYLE(app.mode)] :
             app.mode == MODE_MIRROR ? "LED mirror" : app.mode == MODE_SCOPE ? "LED scope" : "LED spectrum");
    set_note(t);
}

static void add_file_cb(const char *path)
{
    if (pl_find(&pl, path) < 0) pl_add(&pl, path, aw_choose_name);
}

static void open_files(int play)
{
    int before = pl.n;
    if (aw_choose_files(add_file_cb) < 0) {
        set_note("AmiWave needs \"Music and audio\" allowed: Settings, Apps, AmiWave, Permissions");
        return;
    }
    if (pl.n > before) {
        char t[64];
        list_save(&pl, "playlist.m3u");
        snprintf(t, sizeof(t), "%d added to the playlist", pl.n - before);
        set_note(t);
        if (play && ps.state != PS_PLAYING) play_index(before);
    }
#ifdef __ANDROID__
    else set_note("No new MP3s found on this device");
#elif defined(AW_IOS)
    else set_note("Copy MP3s to AmiWave in the Files app first");
#endif
}

/* ---- text entry (Open URL, radio search) ---------------------------------- */

enum { TE_NONE, TE_URL, TE_SEARCH };
static int te_kind;
static char te_text[512];
static char te_prompt[64];

static void text_entry(int kind, const char *prompt)
{
    te_kind = kind;
    te_text[0] = 0;
    aw_strlcpy(te_prompt, prompt, sizeof(te_prompt));
    SDL_StartTextInput();
}

static void radio_search(const char *what);
static void list_window_open(int tab);

static void text_done(int ok)
{
    int kind = te_kind;
    te_kind = TE_NONE;
    SDL_StopTextInput();
    if (!ok || !te_text[0]) return;
    if (kind == TE_URL) {
        char u[600];
        if (aw_strnicmp(te_text, "http", 4)) snprintf(u, sizeof(u), "http://%s", te_text);
        else aw_strlcpy(u, te_text, sizeof(u));
        pl_add(&pl, u, NULL);
        list_save(&pl, "playlist.m3u");
        play_index(pl.n - 1);
    } else if (kind == TE_SEARCH) {
        char l1[512];
        aw_utf8_to_latin1(l1, (unsigned char *)te_text, (long)strlen(te_text), sizeof(l1));
        list_window_open(1);
        radio_search(l1);
    }
}

/* ---- the right-click menu (drawn in the window) ---------------------------- */

enum { MP_MAIN, MP_VIS, MP_THEME, MP_SKIN, MP_EQ };
enum {
    M_OPEN = 1, M_URL, M_LIST, M_RADIO, M_FAVS, M_SUB_VIS, M_SUB_THEME, M_SUB_SKIN, M_SUB_EQ,
    M_SHUF, M_REP, M_TITLEMOVE, M_ABOUT, M_QUIT, M_BACK,
    M_VISOFF, M_MODE0 = 100, M_THEME0 = 200, M_SKINNONE = 300, M_SKIN0 = 301,
    M_SKSIZE1 = 400, M_SKSIZE15, M_SKSIZE2, M_SKEQ, M_SKPL, M_SKSMOOTH, M_EQON = 500, M_EQ0 = 501
};
struct MItem { char label[96]; int id; int check; };
static struct MItem mitems[64];
static int nmitems, menu_open, menu_page, menu_x, menu_y, menu_hot = -1, menu_row_h, menu_w, menu_top;
static struct RFont *menu_font;
static int menu_font_px;

static void madd(const char *label, int id, int check)
{
    if (nmitems >= 64) return;
    aw_strlcpy(mitems[nmitems].label, label, sizeof(mitems[0].label));
    mitems[nmitems].id = id;
    mitems[nmitems].check = check;
    nmitems++;
}

static void menu_build(void)
{
    int i;
    nmitems = 0;
    switch (menu_page) {
    case MP_MAIN:
#ifdef AW_MOBILE
        madd("Add the music on this device", M_OPEN, -1);
#else
        madd("Open files...", M_OPEN, -1);
#endif
        madd("Open a stream address...", M_URL, -1);
        madd("Playlist", M_LIST, -1);
        madd("Radio stations", M_RADIO, -1);
        madd("Favourites", M_FAVS, -1);
        madd("", 0, -1);
        madd("Visualiser  >", M_SUB_VIS, -1);
        madd("Colours  >", M_SUB_THEME, -1);
        madd("Winamp skin  >", M_SUB_SKIN, -1);
        madd("Equaliser  >", M_SUB_EQ, -1);
        madd("", 0, -1);
        madd("Shuffle", M_SHUF, app.shuffle);
        madd("Repeat", M_REP, app.repeat);
        madd("Move long titles", M_TITLEMOVE, app.title_move);
        madd("", 0, -1);
        madd("About AmiWave", M_ABOUT, -1);
#ifndef AW_IOS
        madd("Quit", M_QUIT, -1);
#endif
        break;
    case MP_VIS:
        madd("<  Back", M_BACK, -1);
        madd("Off", M_VISOFF, app.visoff);
        madd("LED spectrum", M_MODE0 + MODE_SPECTRUM, !app.visoff && app.mode == MODE_SPECTRUM);
        madd("LED mirror", M_MODE0 + MODE_MIRROR, !app.visoff && app.mode == MODE_MIRROR);
        madd("LED scope", M_MODE0 + MODE_SCOPE, !app.visoff && app.mode == MODE_SCOPE);
        for (i = 1; i < VIZ_STYLES; i++) madd(viz_style_names[i], M_MODE0 + MODE_BB + i - 1, !app.visoff && app.mode == MODE_BB + i - 1);
        break;
    case MP_THEME:
        madd("<  Back", M_BACK, -1);
        for (i = 0; i < NTHEMES; i++) madd(themes[i].name, M_THEME0 + i, app.theme == i);
        break;
    case MP_SKIN:
        madd("<  Back", M_BACK, -1);
        madd("None (AmiWave's own look)", M_SKINNONE, !app.skin[0]);
        skin_scan();
        for (i = 0; i < nskins && nmitems < 54; i++) {
            char t[96];
            const char *n = skin_list[i];
            long l = (long)strlen(n);
            aw_utf8_to_latin1(t, (const unsigned char *)n, l, sizeof(t));
            if (l > 4 && (!aw_strnicmp(n + l - 4, ".wsz", 4) || !aw_strnicmp(n + l - 4, ".zip", 4))) t[strlen(t) - 4] = 0;
            madd(t, M_SKIN0 + i, !strcmp(app.skin, n));
        }
        madd("", 0, -1);
        madd("Size 1x", M_SKSIZE1, app.skin_half == 2);
        madd("Size 1.5x", M_SKSIZE15, app.skin_half == 3);
        madd("Size 2x", M_SKSIZE2, app.skin_half == 4);
        madd("Smooth when bigger", M_SKSMOOTH, app.skin_smooth);
        madd("Show the equaliser", M_SKEQ, app.skin_eq);
        madd("Show the playlist", M_SKPL, app.skin_pl);
        break;
    case MP_EQ:
        madd("<  Back", M_BACK, -1);
        madd("On", M_EQON, app.eq_on);
        for (i = 0; i < NEQ; i++) madd(eq_name[i], M_EQ0 + i, app.eq_p == i);
        break;
    }
}

static void menu_show(int x, int y)
{
    menu_open = 1;
    menu_page = MP_MAIN;
    menu_x = x;
    menu_y = y;
    menu_hot = -1;
    menu_build();
}

static int mrect[64][4];        /* x0 y0 x1 y1 of each item */
static int menu_h;

/* lays the items out; when they don't fit the window's height they wrap
   into more columns */
static void menu_geometry(int fbw, int fbh)
{
    int i, wmax = 0, px = (int)(13 * ui_scale), pad = (int)(4 * ui_scale);
    int cols = 1, colh, x, y, col_w;
    if (menu_font_px != px) { rf_close(menu_font); menu_font = rf_open(&font_book, px); menu_font_px = px; }
    if (!menu_font) return;
    menu_row_h = rf_height(menu_font) + (int)(5 * ui_scale);
    for (i = 0; i < nmitems; i++) { int w = rf_width(menu_font, mitems[i].label); if (w > wmax) wmax = w; }
    col_w = wmax + (int)(40 * ui_scale);
    for (;;) {
        int h = 0, maxh = 0;
        for (i = 0; i < nmitems; i++) {
            int ih = mitems[i].label[0] ? menu_row_h : menu_row_h / 2;
            if (h + ih > fbh - 2 * pad && h) { if (h > maxh) maxh = h; h = 0; }
            h += ih;
        }
        if (h > maxh) maxh = h;
        colh = maxh;
        cols = 1;
        h = 0;
        for (i = 0; i < nmitems; i++) {
            int ih = mitems[i].label[0] ? menu_row_h : menu_row_h / 2;
            if (h + ih > colh && h) { cols++; h = 0; }
            h += ih;
        }
        if (cols * col_w <= fbw || menu_row_h <= 8) break;
        col_w = fbw / cols;     /* narrower columns; text gets clipped */
        break;
    }
    menu_w = cols * col_w;
    menu_h = colh + 2 * pad;
    x = menu_x; y = menu_y;
    if (x + menu_w > fbw) x = fbw - menu_w;
    if (x < 0) x = 0;
    if (y + menu_h > fbh) y = fbh - menu_h;
    if (y < 0) y = 0;
    menu_top = y;
    {
        int c = 0, h = 0;
        for (i = 0; i < nmitems; i++) {
            int ih = mitems[i].label[0] ? menu_row_h : menu_row_h / 2;
            if (h + ih > colh && h) { c++; h = 0; }
            if (!h && !mitems[i].label[0]) { mrect[i][0] = mrect[i][1] = mrect[i][2] = mrect[i][3] = -1; continue; }
            mrect[i][0] = x + c * col_w; mrect[i][1] = y + pad + h;
            mrect[i][2] = x + (c + 1) * col_w; mrect[i][3] = y + pad + h + ih;
            h += ih;
        }
    }
    menu_x = x;
}

/* the row under the pointer, -1 none */
static int menu_row_at(int x, int y)
{
    int i;
    for (i = 0; i < nmitems; i++)
        if (mitems[i].label[0] && x >= mrect[i][0] && x < mrect[i][2] && y >= mrect[i][1] && y < mrect[i][3]) return i;
    return -1;
}

static int menu_inside(int x, int y)
{
    return x >= menu_x && x < menu_x + menu_w && y >= menu_top && y < menu_top + menu_h;
}

static void draw_menu(struct RBuf *b)
{
    int i;
    menu_geometry(b->w, b->h);
    if (!menu_font) return;
    rg_rrect(b, TOFX(menu_x + 3), TOFX(menu_top + 4), TOFX(menu_x + menu_w + 3), TOFX(menu_top + menu_h + 4), TOFX(8), RGB(0, 0, 0), 90);
    rg_rrect(b, TOFX(menu_x), TOFX(menu_top), TOFX(menu_x + menu_w), TOFX(menu_top + menu_h), TOFX(8), RGB(24, 24, 36), 242);
    for (i = 0; i < nmitems; i++) {
        int x0 = mrect[i][0], y0 = mrect[i][1], x1 = mrect[i][2], y1 = mrect[i][3];
        if (x0 < 0) continue;
        if (!mitems[i].label[0]) {
            rg_rect(b, x0 + 10, (y0 + y1) / 2, x1 - 10, (y0 + y1) / 2, RGB(90, 90, 110), 255);
            continue;
        }
        if (i == menu_hot)
            rg_rrect(b, TOFX(x0 + 4), TOFX(y0), TOFX(x1 - 4), TOFX(y1), TOFX(5), RGB(220, 80, 150), 220);
        if (mitems[i].check > 0)
            rg_disc(b, TOFX(x0 + (int)(14 * ui_scale)), TOFX((y0 + y1) / 2), TOFX((int)(3 * ui_scale + 1)), RGB(255, 255, 255), 255);
        rf_text(b, menu_font, x0 + (int)(24 * ui_scale), y0 + (y1 - y0 - rf_height(menu_font)) / 2 + rf_ascent(menu_font),
                mitems[i].label, x1 - x0 - (int)(28 * ui_scale), RGB(240, 240, 250), 255);
    }
}

static void about(void);
static void set_skin(const char *name);

static void menu_pick(int id)
{
    int keep = 0;
    if (id == M_BACK) { menu_page = MP_MAIN; keep = 1; }
    else if (id == M_SUB_VIS) { menu_page = MP_VIS; keep = 1; }
    else if (id == M_SUB_THEME) { menu_page = MP_THEME; keep = 1; }
    else if (id == M_SUB_SKIN) { menu_page = MP_SKIN; keep = 1; }
    else if (id == M_SUB_EQ) { menu_page = MP_EQ; keep = 1; }
    else if (id == M_OPEN) open_files(1);
    else if (id == M_URL) text_entry(TE_URL, "Stream address (http:// or https://)");
    else if (id == M_LIST) list_window_open(0);
    else if (id == M_RADIO) list_window_open(1);
    else if (id == M_FAVS) list_window_open(2);
    else if (id == M_SHUF) { app.shuffle = !app.shuffle; set_note(app.shuffle ? "Shuffle on" : "Shuffle off"); }
    else if (id == M_REP) { app.repeat = !app.repeat; set_note(app.repeat ? "Repeat on" : "Repeat off"); }
    else if (id == M_TITLEMOVE) app.title_move = !app.title_move;
    else if (id == M_ABOUT) about();
    else if (id == M_QUIT) quit = 1;
    else if (id == M_VISOFF) { app.visoff = 1; sk_vis = 2; set_note("Visualiser: off"); }
    else if (id >= M_MODE0 && id < M_MODE0 + NMODES) set_mode(id - M_MODE0);
    else if (id >= M_THEME0 && id < M_THEME0 + NTHEMES) { app.theme = id - M_THEME0; hq_force_full = 1; }
    else if (id == M_SKINNONE) set_skin("");
    else if (id >= M_SKIN0 && id < M_SKIN0 + MAX_SKINS) set_skin(skin_list[id - M_SKIN0]);
    else if (id >= M_SKSIZE1 && id <= M_SKSIZE2) { app.skin_half = 2 + (id - M_SKSIZE1); if (skin_mode) skin_resize(); }
    else if (id == M_SKSMOOTH) { app.skin_smooth = !app.skin_smooth; skinwin_smooth = app.skin_smooth; if (skin_mode) skin_resize(); }
    else if (id == M_SKEQ) { app.skin_eq = !app.skin_eq; if (skin_mode) skin_resize(); }
    else if (id == M_SKPL) { app.skin_pl = !app.skin_pl; if (skin_mode) skin_resize(); }
    else if (id == M_EQON) { app.eq_on = !app.eq_on; eq_send(); }
    else if (id >= M_EQ0 && id < M_EQ0 + NEQ) {
        app.eq_p = id - M_EQ0;
        memcpy(app.eq_band, eq_preset[app.eq_p], 10);
        app.eq_pre = 0;
        app.eq_on = app.eq_p != 0;
        eq_send();
    }
    if (keep) { menu_hot = -1; menu_build(); }
    else menu_open = 0;
}

static int te_ok[4], te_cancel[4];

/* 1 OK, 2 Cancel, 0 elsewhere */
static int te_hit(int x, int y)
{
    if (x >= te_ok[0] && x < te_ok[2] && y >= te_ok[1] && y < te_ok[3]) return 1;
    if (x >= te_cancel[0] && x < te_cancel[2] && y >= te_cancel[1] && y < te_cancel[3]) return 2;
    return 0;
}

static void draw_text_entry(struct RBuf *b)
{
    static struct RFont *f;
    static int fpx;
    int px = (int)(15 * ui_scale), w, h, x, y, lh, bw;
    char shown[600];
    if (fpx != px) { rf_close(f); f = rf_open(&font_book, px); fpx = px; }
    if (!f) return;
    lh = rf_height(f);
    w = b->w - (int)(24 * ui_scale);
    if (w > (int)(560 * ui_scale)) w = (int)(560 * ui_scale);
    h = lh * 4 + px * 3;
    x = (b->w - w) / 2;
#ifdef AW_MOBILE
    y = b->h / 12;              /* above the on-screen keyboard */
#else
    y = (b->h - h) / 2;
#endif
    rg_rrect(b, TOFX(x + 3), TOFX(y + 4), TOFX(x + w + 3), TOFX(y + h + 4), TOFX(10), RGB(0, 0, 0), 90);
    rg_rrect(b, TOFX(x), TOFX(y), TOFX(x + w), TOFX(y + h), TOFX(10), RGB(20, 20, 32), 248);
    rf_text(b, f, x + px, y + px / 2 + rf_ascent(f), te_prompt, w - 2 * px, RGB(200, 200, 220), 255);
    rg_rrect(b, TOFX(x + px / 2), TOFX(y + lh + px), TOFX(x + w - px / 2), TOFX(y + lh * 2 + px + px / 2),
             TOFX(5), RGB(50, 50, 70), 255);
    aw_utf8_to_latin1(shown, (unsigned char *)te_text, (long)strlen(te_text), sizeof(shown) - 2);
    strcat(shown, (tick / 12) % 2 ? "_" : " ");
    {   /* the end of a long line */
        const char *t = shown;
        while (rf_width(f, t) > w - 2 * px && *t) t++;
        rf_text(b, f, x + px, y + lh + px + px / 4 + rf_ascent(f), t, w - 2 * px, RGB(255, 255, 255), 255);
    }
    bw = (w - px * 3) / 2;
    te_cancel[0] = x + px; te_cancel[2] = x + px + bw;
    te_ok[0] = x + w - px - bw; te_ok[2] = x + w - px;
    te_ok[1] = te_cancel[1] = y + h - px / 2 - lh - px;
    te_ok[3] = te_cancel[3] = y + h - px / 2;
    rg_rrect(b, TOFX(te_cancel[0]), TOFX(te_cancel[1]), TOFX(te_cancel[2]), TOFX(te_cancel[3]), TOFX(7), RGB(255, 255, 255), 40);
    rg_rrect(b, TOFX(te_ok[0]), TOFX(te_ok[1]), TOFX(te_ok[2]), TOFX(te_ok[3]), TOFX(7), RGB(220, 80, 150), 230);
    rf_text(b, f, te_cancel[0] + (bw - rf_width(f, "Cancel")) / 2, te_cancel[1] + (te_cancel[3] - te_cancel[1] - lh) / 2 + rf_ascent(f),
            "Cancel", bw, RGB(255, 255, 255), 255);
    rf_text(b, f, te_ok[0] + (bw - rf_width(f, "OK")) / 2, te_ok[1] + (te_ok[3] - te_ok[1] - lh) / 2 + rf_ascent(f),
            "OK", bw, RGB(255, 255, 255), 255);
}

static void draw_overlays(struct RBuf *b)
{
    if (menu_open) draw_menu(b);
    if (te_kind) draw_text_entry(b);
}

/* ---- the list window: playlist, radio, favourites -------------------------- */

static SDL_Window *lwin;
static SDL_Renderer *lren;
static SDL_Texture *ltex;
static int ltex_w, ltex_h;
static uint32_t *lfb;
static long lfb_size;
static int ltab, lsel = -1, ltop, l_dc_row = -1;
static unsigned long l_dc_t;
static struct Station stations[RADIO_MAX];
static int nstations;
static char radio_msg[128] = "Top stations: press Top or Search";
static SDL_Thread *radio_th;
static volatile int radio_done;
static char radio_what[256];
static struct Station radio_res[RADIO_MAX];
static int radio_n;
static char radio_err[128];
static struct RFont *lfont, *lfont_b;
static int lfont_px;
static float lscale = 1;

struct LBtn { const char *label; int id; int x0, y0, x1, y1; };
static struct LBtn lbtn[8];
static int nlbtn;
static int ltab_x[3], ltab_w;

static int radio_thread(void *ud)
{
    (void)ud;
    radio_n = radio_fetch(radio_what, radio_res, RADIO_MAX, radio_err, sizeof(radio_err));
    radio_done = 1;
    return 0;
}

static void radio_search(const char *what)
{
    if (radio_th) return;
    aw_strlcpy(radio_what, what ? what : "", sizeof(radio_what));
    snprintf(radio_msg, sizeof(radio_msg), what && *what ? "Searching for %s..." : "Fetching the top stations...", what);
    radio_done = 0;
    radio_th = SDL_CreateThread(radio_thread, "AmiWave radio", NULL);
}

static void radio_poll(void)
{
    if (radio_th && radio_done) {
        SDL_WaitThread(radio_th, NULL);
        radio_th = NULL;
        nstations = radio_n;
        memcpy(stations, radio_res, sizeof(stations[0]) * (size_t)radio_n);
        if (nstations) snprintf(radio_msg, sizeof(radio_msg), "%d stations%s%s", nstations, radio_what[0] ? " for " : "", radio_what);
        else aw_strlcpy(radio_msg, radio_err, sizeof(radio_msg));
        lsel = -1;
        ltop = 0;
    }
}

static void list_window_open(int tab)
{
    ltab = tab;
    lsel = -1;
    ltop = 0;
    if (tab == 1 && !nstations && !radio_th) radio_search("");
#ifdef AW_MOBILE
    panel_on = 1;               /* phones: a panel in the one window */
    scr_w = 0;                  /* lay out again */
    return;
#endif
    if (lwin) { SDL_RaiseWindow(lwin); return; }
    lwin = SDL_CreateWindow("AmiWave Playlist", app.lx >= 0 ? app.lx : SDL_WINDOWPOS_CENTERED,
                            app.ly >= 0 ? app.ly : SDL_WINDOWPOS_CENTERED, app.lw, app.lh,
                            SDL_WINDOW_RESIZABLE | SDL_WINDOW_ALLOW_HIGHDPI);
    if (!lwin) return;
    SDL_SetWindowMinimumSize(lwin, 300, 240);
    lren = SDL_CreateRenderer(lwin, -1, SDL_RENDERER_ACCELERATED | SDL_RENDERER_PRESENTVSYNC);
    if (!lren) lren = SDL_CreateRenderer(lwin, -1, 0);
}

static void list_window_close(void)
{
#ifdef AW_MOBILE
    panel_on = 0;
    scr_w = 0;
#endif
    if (!lwin) return;
    SDL_GetWindowPosition(lwin, &app.lx, &app.ly);
    SDL_GetWindowSize(lwin, &app.lw, &app.lh);
    if (ltex) SDL_DestroyTexture(ltex);
    if (lren) SDL_DestroyRenderer(lren);
    SDL_DestroyWindow(lwin);
    lwin = NULL; lren = NULL; ltex = NULL;
}

static int list_count(void) { return ltab == 0 ? pl.n : ltab == 1 ? nstations : favs.n; }

static void list_row_text(int i, char *out, long size)
{
    if (ltab == 0) snprintf(out, (size_t)size, "%d. %s", i + 1, pl.it[i].name);
    else if (ltab == 1) {
        if (stations[i].bitrate) snprintf(out, (size_t)size, "%s   (%d kbps%s%s)", stations[i].name, stations[i].bitrate,
                                         stations[i].country[0] ? ", " : "", stations[i].country);
        else snprintf(out, (size_t)size, "%s", stations[i].name);
    } else snprintf(out, (size_t)size, "%s", favs.it[i].name);
}

enum { LB_ADD = 1, LB_URL, LB_REM, LB_CLEAR, LB_TOP, LB_SEARCH, LB_PLAY, LB_TOLIST, LB_FAV, LB_FAVREM };

static int lrow_h, llist_y0, llist_y1, lpad;

static void list_layout(int w, int h)
{
    int i, bx, bh;
    const struct { const char *l; int id; } *set;
#ifdef AW_MOBILE
    static const struct { const char *l; int id; } s0[] = { {"Add music", LB_ADD},
#else
    static const struct { const char *l; int id; } s0[] = { {"Add files", LB_ADD},
#endif
        {"Add address", LB_URL}, {"Remove", LB_REM}, {"Clear", LB_CLEAR}, {NULL, 0} };
    static const struct { const char *l; int id; } s1[] = { {"Top", LB_TOP}, {"Search...", LB_SEARCH}, {"Play", LB_PLAY}, {"To playlist", LB_TOLIST}, {"Favourite", LB_FAV}, {NULL, 0} };
    static const struct { const char *l; int id; } s2[] = { {"Play", LB_PLAY}, {"To playlist", LB_TOLIST}, {"Remove", LB_FAVREM}, {NULL, 0} };
    int px = (int)(14 * lscale);
    if (lfont_px != px) {
        rf_close(lfont); rf_close(lfont_b);
        lfont = rf_open(&font_book, px);
        lfont_b = rf_open(&font_bold, px);
        lfont_px = px;
    }
    lpad = (int)(8 * lscale);
    lrow_h = rf_height(lfont) + (int)(6 * lscale);
    ltab_w = (w - 2 * lpad) / 3;
    for (i = 0; i < 3; i++) ltab_x[i] = lpad + i * ltab_w;
    llist_y0 = lpad + lrow_h + lpad + lrow_h;       /* tabs, the message line */
    bh = lrow_h + (int)(6 * lscale);
    llist_y1 = h - lpad - bh - lpad;
    set = ltab == 0 ? (const void *)s0 : ltab == 1 ? (const void *)s1 : (const void *)s2;
    nlbtn = 0;
    for (i = 0; set[i].l; i++) nlbtn++;
    bx = lpad;
    for (i = 0; i < nlbtn; i++) {
        int bw = (w - 2 * lpad - (nlbtn - 1) * lpad / 2) / nlbtn;
        lbtn[i].label = set[i].l;
        lbtn[i].id = set[i].id;
        lbtn[i].x0 = bx; lbtn[i].x1 = bx + bw;
        lbtn[i].y0 = h - lpad - bh; lbtn[i].y1 = h - lpad;
        bx += bw + lpad / 2;
    }
}

static int list_buf(int w, int h)
{
    if ((long)w * h * 4 > lfb_size) { free(lfb); lfb = malloc((size_t)w * h * 4); lfb_size = lfb ? (long)w * h * 4 : 0; }
    return lfb != NULL;
}

/* the list, into lfb (w x h) */
static void list_draw(int w, int h)
{
    int i, rows;
    struct RBuf b;
    char t[600];
    list_layout(w, h);
    if (!lfont) return;
    b.px = lfb; b.w = w; b.h = h; b.cx0 = b.cy0 = 0; b.cx1 = b.cy1 = 0;
    {   /* the theme's background, top to bottom */
        const unsigned char (*bg)[3] = themes[app.theme].bg;
        int y;
        for (y = 0; y < h; y++) {
            int k = y * 255 / (h > 1 ? h - 1 : 1);
            uint32_t c = 0xFF000000u | (uint32_t)((bg[0][0] * (255 - k) + bg[1][0] * k) / 255) << 16 |
                         (uint32_t)((bg[0][1] * (255 - k) + bg[1][1] * k) / 255) << 8 | (uint32_t)((bg[0][2] * (255 - k) + bg[1][2] * k) / 255);
            uint32_t *p = lfb + (long)y * w;
            int x;
            for (x = 0; x < w; x++) p[x] = c;
        }
    }
    /* tabs */
    for (i = 0; i < 3; i++) {
        static const char *const tn[3] = { "Playlist", "Radio stations", "Favourites" };
        int x0 = ltab_x[i] + 2, x1 = ltab_x[i] + ltab_w - 2;
        rg_rrect(&b, TOFX(x0), TOFX(lpad), TOFX(x1), TOFX(lpad + lrow_h), TOFX(6), i == ltab ? RGB(220, 80, 150) : RGB(60, 60, 80), i == ltab ? 230 : 160);
        rf_text(&b, lfont_b, x0 + (x1 - x0 - rf_width(lfont_b, tn[i])) / 2, lpad + (lrow_h - rf_height(lfont_b)) / 2 + rf_ascent(lfont_b),
                tn[i], x1 - x0, RGB(255, 255, 255), 255);
    }
    /* the line under the tabs */
#ifdef AW_MOBILE
    if (ltab == 0) snprintf(t, sizeof(t), "%d tracks and stations   (tap twice to play)", pl.n);
#else
    if (ltab == 0) snprintf(t, sizeof(t), "%d tracks and stations   (double-click to play; drop files here)", pl.n);
#endif
    else if (ltab == 1) aw_strlcpy(t, radio_msg, sizeof(t));
    else snprintf(t, sizeof(t), "%d favourites   (the star in the main window adds one)", favs.n);
    rf_text(&b, lfont, lpad, lpad + lrow_h + lpad / 2 + rf_ascent(lfont), t, w - 2 * lpad, RGB(190, 190, 210), 255);
    /* rows */
    rows = (llist_y1 - llist_y0) / lrow_h;
    if (ltop > list_count() - rows) ltop = list_count() - rows;
    if (ltop < 0) ltop = 0;
    rg_rrect(&b, TOFX(lpad), TOFX(llist_y0 - 2), TOFX(w - lpad), TOFX(llist_y1 + 2), TOFX(6), RGB(0, 0, 0), 90);
    for (i = 0; i < rows && ltop + i < list_count(); i++) {
        int k = ltop + i, y = llist_y0 + i * lrow_h;
        int playing = ltab == 0 ? (k == app.cur) : ltab == 2 ? (app.cur >= 0 && app.cur < pl.n && !strcmp(favs.it[k].loc, pl.it[app.cur].loc)) : 0;
        if (k == lsel) rg_rect(&b, lpad + 2, y, w - lpad - 3, y + lrow_h - 1, RGB(220, 80, 150), 150);
        list_row_text(k, t, sizeof(t));
        rf_text(&b, playing ? lfont_b : lfont, lpad + lpad, y + (lrow_h - rf_height(lfont)) / 2 + rf_ascent(lfont), t, w - 4 * lpad,
                playing ? RGB(255, 220, 120) : RGB(240, 240, 250), 255);
    }
    if (list_count() > rows) {      /* a scroll bar */
        int th = (llist_y1 - llist_y0) * rows / list_count(), ty = llist_y0 + (llist_y1 - llist_y0 - th) * ltop / (list_count() - rows);
        rg_rrect(&b, TOFX(w - lpad - 6), TOFX(ty), TOFX(w - lpad - 2), TOFX(ty + th), TOFX(2), RGB(255, 255, 255), 120);
    }
    for (i = 0; i < nlbtn; i++) {
        struct LBtn *q = &lbtn[i];
        rg_rrect(&b, TOFX(q->x0), TOFX(q->y0), TOFX(q->x1), TOFX(q->y1), TOFX(7), RGB(255, 255, 255), 40);
        rf_text(&b, lfont, q->x0 + (q->x1 - q->x0 - rf_width(lfont, q->label)) / 2, q->y0 + (q->y1 - q->y0 - rf_height(lfont)) / 2 + rf_ascent(lfont),
                q->label, q->x1 - q->x0 - 4, RGB(255, 255, 255), 255);
    }
}

/* the desktop's own list window */
static void list_render(void)
{
    int w, h, ww, wh;
    if (!lwin || !lren) return;
    SDL_GetRendererOutputSize(lren, &w, &h);
    SDL_GetWindowSize(lwin, &ww, &wh);
    lscale = ww ? (float)w / ww : 1;
    if (!list_buf(w, h)) return;
    if (!ltex || ltex_w != w || ltex_h != h) {
        if (ltex) SDL_DestroyTexture(ltex);
        ltex = SDL_CreateTexture(lren, SDL_PIXELFORMAT_ARGB8888, SDL_TEXTUREACCESS_STREAMING, w, h);
        ltex_w = w; ltex_h = h;
    }
    list_draw(w, h);
    SDL_UpdateTexture(ltex, NULL, lfb, w * 4);
    SDL_RenderClear(lren);
    SDL_RenderCopy(lren, ltex, NULL, NULL);
    SDL_RenderPresent(lren);
}

/* phones: the list as a panel of the main picture */
static void panel_render(void)
{
    if (!panel_on || panel_dst.w <= 0 || panel_dst.h <= 0) return;
    lscale = ui_scale;
    if (!list_buf(panel_dst.w, panel_dst.h)) return;
    list_draw(panel_dst.w, panel_dst.h);
    blit_scaled(lfb, panel_dst.w, panel_dst.h, &panel_dst);
}

static void list_play(int k)
{
    if (k < 0 || k >= list_count()) return;
    if (ltab == 0) play_index(k);
    else {
        const char *loc = ltab == 1 ? stations[k].url : favs.it[k].loc;
        const char *nm = ltab == 1 ? stations[k].name : favs.it[k].name;
        int i = pl_find(&pl, loc);
        if (i < 0) { pl_add(&pl, loc, nm); i = pl.n - 1; list_save(&pl, "playlist.m3u"); }
        play_index(i);
    }
}

static void list_button(int id)
{
    switch (id) {
    case LB_ADD: open_files(0); break;
    case LB_URL: text_entry(TE_URL, "Stream address (http:// or https://)"); SDL_RaiseWindow(win); break;
    case LB_REM:
        if (lsel >= 0 && lsel < pl.n) {
            pl_remove(&pl, lsel);
            if (app.cur > lsel) app.cur--;
            else if (app.cur == lsel) app.cur = -1;
            if (lsel >= pl.n) lsel = pl.n - 1;
            list_save(&pl, "playlist.m3u");
        }
        break;
    case LB_CLEAR: pl.n = 0; app.cur = -1; lsel = -1; list_save(&pl, "playlist.m3u"); break;
    case LB_TOP: radio_search(""); break;
    case LB_SEARCH: text_entry(TE_SEARCH, "Search the radio stations"); SDL_RaiseWindow(win); break;
    case LB_PLAY: list_play(lsel); break;
    case LB_TOLIST:
        if (lsel >= 0 && lsel < list_count()) {
            const char *loc = ltab == 1 ? stations[lsel].url : favs.it[lsel].loc;
            const char *nm = ltab == 1 ? stations[lsel].name : favs.it[lsel].name;
            if (pl_find(&pl, loc) < 0) { pl_add(&pl, loc, nm); list_save(&pl, "playlist.m3u"); }
            aw_strlcpy(radio_msg, "Added to the playlist", sizeof(radio_msg));
        }
        break;
    case LB_FAV:
        if (lsel >= 0 && lsel < nstations && pl_find(&favs, stations[lsel].url) < 0) {
            pl_add(&favs, stations[lsel].url, stations[lsel].name);
            list_save(&favs, "favourites.m3u");
            aw_strlcpy(radio_msg, "Added to the favourites", sizeof(radio_msg));
        }
        break;
    case LB_FAVREM:
        if (lsel >= 0 && lsel < favs.n) { pl_remove(&favs, lsel); list_save(&favs, "favourites.m3u"); if (lsel >= favs.n) lsel = favs.n - 1; }
        break;
    }
}

/* the pointer in the list, in its own pixels; a drag scrolls it */
static int l_down, l_down_y, l_down_top, l_dragged;

static void list_down(int x, int y)
{
    int i;
    l_down = 0;
    if (y >= lpad && y < lpad + lrow_h) {
        for (i = 0; i < 3; i++) if (x >= ltab_x[i] && x < ltab_x[i] + ltab_w) {
            ltab = i; lsel = -1; ltop = 0;
            if (i == 1 && !nstations && !radio_th) radio_search("");
        }
    } else if (y >= llist_y0 && y < llist_y1) {
        l_down = 1;
        l_down_y = y;
        l_down_top = ltop;
        l_dragged = 0;
    } else {
        for (i = 0; i < nlbtn; i++)
            if (x >= lbtn[i].x0 && x < lbtn[i].x1 && y >= lbtn[i].y0 && y < lbtn[i].y1) list_button(lbtn[i].id);
    }
}

static void list_move(int x, int y)
{
    (void)x;
    if (!l_down || !lrow_h) return;
    if (!l_dragged && abs(y - l_down_y) > lrow_h / 2) l_dragged = 1;
    if (l_dragged) ltop = l_down_top - (y - l_down_y) / lrow_h;
}

static void list_up(int x, int y)
{
    (void)x;
    if (l_down && !l_dragged && lrow_h) {
        int k = ltop + (l_down_y - llist_y0) / lrow_h;
        if (k < list_count()) {
            if (k == l_dc_row && SDL_GetTicks() - l_dc_t < 450) { list_play(k); l_dc_row = -1; }
            else { l_dc_row = k; l_dc_t = SDL_GetTicks(); }
            lsel = k;
        }
    }
    l_down = 0;
    (void)y;
}

static void list_key(SDL_Keycode k)
{
    int rows;
    if (k == SDLK_DOWN && lsel < list_count() - 1) lsel++;
    else if (k == SDLK_UP && lsel > 0) lsel--;
    else if (k == SDLK_RETURN) list_play(lsel);
    else if (k == SDLK_DELETE && ltab == 0) list_button(LB_REM);
    else if (k == SDLK_ESCAPE) { list_window_close(); return; }
    rows = (llist_y1 - llist_y0) / (lrow_h ? lrow_h : 1);
    if (lsel >= 0 && lsel < ltop) ltop = lsel;
    if (lsel >= ltop + rows) ltop = lsel - rows + 1;
}

/* events for the desktop's list window */
static void list_event(SDL_Event *e)
{
    if (!lwin) return;
    if (e->type == SDL_WINDOWEVENT && e->window.event == SDL_WINDOWEVENT_CLOSE) { list_window_close(); return; }
    if (e->type == SDL_MOUSEBUTTONDOWN && e->button.button == SDL_BUTTON_LEFT)
        list_down((int)(e->button.x * lscale), (int)(e->button.y * lscale));
    else if (e->type == SDL_MOUSEBUTTONUP && e->button.button == SDL_BUTTON_LEFT)
        list_up((int)(e->button.x * lscale), (int)(e->button.y * lscale));
    else if (e->type == SDL_MOUSEMOTION)
        list_move((int)(e->motion.x * lscale), (int)(e->motion.y * lscale));
    else if (e->type == SDL_MOUSEWHEEL) ltop -= e->wheel.y * 3;
    else if (e->type == SDL_KEYDOWN) list_key(e->key.keysym.sym);
    else if (e->type == SDL_DROPFILE) {
        pl_add(&pl, e->drop.file, NULL);
        list_save(&pl, "playlist.m3u");
        SDL_free(e->drop.file);
    }
}

/* ---- skins: choosing one ---------------------------------------------------- */

static int norm_w, norm_h;

static void apply_window_mode(void)
{
    int want = app.skin[0] && skin_loaded;
    if (want && !skin_mode) {
        skin_mode = 1;
#ifndef AW_MOBILE
        SDL_GetWindowSize(win, &norm_w, &norm_h);
        SDL_SetWindowBordered(win, SDL_FALSE);
        SDL_SetWindowResizable(win, SDL_FALSE);
#endif
        skinwin_smooth = app.skin_smooth;
        skin_resize();
        sk_vis = app.visoff ? 2 : IS_BB(app.mode) ? SKV_STYLE + BB_STYLE(app.mode) - 1 : app.mode == MODE_SCOPE ? 1 : 0;
    } else if (!want && skin_mode) {
        skin_mode = 0;
        skinwin_free(&skw);
#ifndef AW_MOBILE
        SDL_SetWindowBordered(win, SDL_TRUE);
        SDL_SetWindowResizable(win, SDL_TRUE);
        SDL_SetWindowSize(win, norm_w ? norm_w : app.w, norm_h ? norm_h : app.h);
#endif
    } else if (want) skin_resize();
    scr_w = 0;
    lay.w = 0;
    setup_vis();
    hq_force_full = 1;
}

static void set_skin(const char *name)
{
    aw_strlcpy(app.skin, name, sizeof(app.skin));
    if (name[0] && !skin_load(name)) {
        set_note("That skin couldn't be read");
        app.skin[0] = 0;
    }
    apply_window_mode();
}

/* ---- skins: the mouse -------------------------------------------------------- */

static void skin_action(int h)
{
    switch (h) {
    case SKH_CLOSE: quit = 1; break;
    case SKH_MINIMIZE: SDL_MinimizeWindow(win); break;
    case SKH_OPTIONS: case SKH_ABOUT: menu_show(10, 10); break;
    case SKH_SHADE: app.skin_eq = app.skin_pl = 0; skin_resize(); break;
    case SKH_PREV: case SKH_PL_PREV: next_track(-1); break;
    case SKH_NEXT: case SKH_PL_NEXT: next_track(1); break;
    case SKH_PLAY: case SKH_PL_PLAY:
        if (ps.state == PS_PAUSED) player_pause(0);
        else if (sk_sel >= 0 && sk_sel != app.cur && app.skin_pl) play_index(sk_sel);
        else play_index(app.cur < 0 ? 0 : app.cur);
        break;
    case SKH_PAUSE: case SKH_PL_PAUSE: if (ps.state == PS_PLAYING || ps.state == PS_PAUSED) player_pause(ps.state == PS_PLAYING); break;
    case SKH_STOP: case SKH_PL_STOP: player_stop(); break;
    case SKH_EJECT: case SKH_PL_EJECT: open_files(1); break;
    case SKH_SHUFFLE: app.shuffle = !app.shuffle; skin_note(app.shuffle ? "Shuffle on" : "Shuffle off"); break;
    case SKH_REPEAT: app.repeat = !app.repeat; skin_note(app.repeat ? "Repeat on" : "Repeat off"); break;
    case SKH_EQBTN: app.skin_eq = !app.skin_eq; skin_resize(); break;
    case SKH_PLBTN: app.skin_pl = !app.skin_pl; skin_resize(); break;
    case SKH_EQ_CLOSE: app.skin_eq = 0; skin_resize(); break;
    case SKH_PL_CLOSE: app.skin_pl = 0; skin_resize(); break;
    case SKH_EQ_ON: app.eq_on = !app.eq_on; skin_note(app.eq_on ? "Equaliser on" : "Equaliser off"); eq_send(); break;
    case SKH_EQ_AUTO: skin_note("EQ: use Presets to step through"); break;
    case SKH_EQ_PRESETS: {
        char t[64];
        app.eq_p = (app.eq_p + 1) % NEQ;
        memcpy(app.eq_band, eq_preset[app.eq_p], 10);
        app.eq_pre = 0;
        app.eq_on = 1;
        snprintf(t, sizeof(t), "EQ preset: %s", eq_name[app.eq_p]);
        skin_note(t);
        eq_send();
        break;
    }
    case SKH_PL_ADD: open_files(0); break;
    case SKH_PL_REM:
        if (sk_sel >= 0 && sk_sel < pl.n) {
            pl_remove(&pl, sk_sel);
            if (app.cur > sk_sel) app.cur--;
            list_save(&pl, "playlist.m3u");
        }
        break;
    case SKH_PL_SEL: sk_sel = app.cur; break;
    case SKH_PL_MISC: list_window_open(1); break;
    case SKH_PL_LISTBTN: list_window_open(0); break;
    }
}

static void skin_slide(int what, int x, int y)
{
    struct SkinState s;
    int v;
    skin_state(&s);
    v = skinwin_value(&skw, &s, what, x, y);
    if (what == SKH_VOLUME) set_volume((v * 64 + 500) / 1000);
    else if (what == SKH_POS) seek_pm = v;
    else if (what == SKH_PL_SCROLL) sk_top = v;
    else if (what == SKH_EQ_PRE) { if (app.eq_pre != v) { app.eq_pre = v; eq_send(); } }
    else if (what >= SKH_EQ_BAND0 && what < SKH_EQ_BAND0 + 10) {
        int b = what - SKH_EQ_BAND0;
        if (app.eq_band[b] != v) { app.eq_band[b] = (signed char)v; eq_send(); }
    }
}

static void skin_down(int x, int y, int shift)
{
    struct SkinState s;
    int h;
    skin_state(&s);
    h = skinwin_hit(&skw, &s, x, y);
    switch (h) {
    case SKH_NONE: case SKH_DRAG: break;
    case SKH_TIME: sk_remaining = !sk_remaining; break;
    case SKH_VIS: {
        static const char *const own[3] = { "Visualiser: analyser", "Visualiser: scope", "Visualiser: off" };
        int last = SKV_STYLE + VIZ_STYLES - 2, cur = app.visoff ? 2 : sk_vis;
        if (!shift) sk_vis = cur == 1 ? SKV_STYLE : cur == last ? 2 : cur == 2 ? 0 : cur + 1;
        else sk_vis = cur == SKV_STYLE ? 1 : cur == 0 ? 2 : cur == 2 ? last : cur - 1;
        app.visoff = sk_vis == 2;
        if (sk_vis >= SKV_STYLE) {
            char t[64];
            snprintf(t, sizeof(t), "Visualiser: %s", viz_style_names[sk_vis - SKV_STYLE + 1]);
            skin_note(t);
        } else skin_note(own[sk_vis]);
        break;
    }
    case SKH_BALANCE: break;
    case SKH_PL_LIST: {
        int row = skinwin_value(&skw, &s, SKH_PL_LIST, x, y);
        if (row >= 0) {
            if (row == sk_dc_row && SDL_GetTicks() - sk_dc_t < 450) { play_index(row); sk_dc_row = -1; }
            else { sk_dc_row = row; sk_dc_t = SDL_GetTicks(); }
            sk_sel = row;
        }
        break;
    }
    case SKH_VOLUME: case SKH_POS: case SKH_PL_SCROLL: case SKH_EQ_PRE:
        if (h == SKH_POS) seeking = 1;
        sk_drag = h;
        skw.pressed = h;
        skin_slide(h, x, y);
        break;
    default:
        if (h >= SKH_EQ_BAND0 && h < SKH_EQ_BAND0 + 10) { sk_drag = h; skw.pressed = h; skin_slide(h, x, y); }
        else { sk_btn = h; skw.pressed = h; }
        break;
    }
}

static void skin_up(int x, int y)
{
    struct SkinState s;
    if (sk_drag == SKH_POS) { seeking = 0; seek_show = 25; player_seek(seek_pm); }
    if (sk_btn) {
        int b = sk_btn;
        skin_state(&s);
        sk_btn = 0;
        skw.pressed = 0;
        if (skinwin_hit(&skw, &s, x, y) == b) skin_action(b);
    }
    sk_drag = 0;
    skw.pressed = 0;
}

static void skin_move(int x, int y)
{
    if (sk_drag) skin_slide(sk_drag, x, y);
    else if (sk_btn) {
        struct SkinState s;
        skin_state(&s);
        skw.pressed = skinwin_hit(&skw, &s, x, y) == sk_btn ? sk_btn : 0;
    }
}

/* ---- the AmiWave look: the mouse ---------------------------------------------- */

static int progress_hit(int x, int y)
{
    return x >= lay.pb_x0 - 6 && x <= lay.pb_x1 + 6 && y >= lay.pb_y - lay.h / 25 && y <= lay.pb_y + lay.h / 25;
}

static int volume_hit(int x, int y)
{
    return x >= lay.vol_icon_x - lay.vol_r && x <= lay.vol_x1 + lay.vol_r && y >= lay.pb_y - lay.h / 22 && y <= lay.pb_y + lay.h / 22;
}

static int at_permille(int x, int x0, int x1)
{
    long pm = (long)(x - x0) * 1000 / (x1 - x0 ? x1 - x0 : 1);
    return pm < 0 ? 0 : pm > 1000 ? 1000 : (int)pm;
}

static void press(int b)
{
    switch (b) {
    case B_PREV: next_track(-1); break;
    case B_PLAY: play_pause(); break;
    case B_NEXT: next_track(1); break;
    case B_STAR: toggle_fav(); break;
    case B_MODE: set_mode(app.visoff ? app.mode : app.mode + 1); break;
    case B_THEME: app.theme = (app.theme + 1) % NTHEMES; hq_force_full = 1; break;
    case B_LIST: if (lwin || panel_on) list_window_close(); else list_window_open(0); break;
    case B_SHUF: app.shuffle = !app.shuffle; set_note(app.shuffle ? "Shuffle on" : "Shuffle off"); break;
    case B_REP: app.repeat = !app.repeat; set_note(app.repeat ? "Repeat on: the playlist starts again at its end" : "Repeat off"); break;
    }
}

static void main_down(int x, int y)
{
    if (progress_hit(x, y) && ps.seekable && !ps.stream && ps.duration_ms) {
        seeking = 1;
        seek_pm = at_permille(x, lay.pb_x0, lay.pb_x1);
        return;
    }
    if (volume_hit(x, y)) {
        if (x < lay.vol_x0 - lay.vol_r) {       /* the speaker: mute / unmute */
            if (app.volume) { vol_before_mute = app.volume; set_volume(0); }
            else set_volume(vol_before_mute ? vol_before_mute : 48);
        } else {
            vol_drag = 1;
            set_volume(at_permille(x, lay.vol_x0, lay.vol_x1) * 64 / 1000);
        }
        return;
    }
    pressed = hit(x, y);
    hover_press = pressed;
}

static void main_up(int x, int y)
{
    if (seeking) { seeking = 0; seek_show = 25; player_seek(seek_pm); }
    vol_drag = 0;
    if (pressed >= 0 && hit(x, y) == pressed) press(pressed);
    pressed = hover_press = -1;
}

static void main_move(int x, int y)
{
    if (seeking) seek_pm = at_permille(x, lay.pb_x0, lay.pb_x1);
    else if (vol_drag) set_volume(at_permille(x, lay.vol_x0, lay.vol_x1) * 64 / 1000);
    else if (pressed >= 0) hover_press = hit(x, y) == pressed ? pressed : -1;
}

/* ---- the visualiser, 25 times a second ------------------------------------------ */

static unsigned long frame_no;          /* 50 a second */

static void update_vis(void)
{
    int bands[VIZ_BANDS], peaks[VIZ_BANDS], i;
    if (ps.state == PS_PLAYING && player_vis(vis_window)) vis_update_spectrum(&vis, vis_window);
    else {
        memset(vis_window, 0, sizeof(vis_window));
        if (ps.state == PS_PAUSED || ps.state == PS_PLAYING) vis_update_fall(&vis);
        else vis_update_idle(&vis);
    }
    viz_ms += 20;
    if (seek_show > 0 && (frame_no & 1)) seek_show--;
    if (!IS_BB(app.mode) && !(skin_mode && sk_vis >= SKV_STYLE)) return;
    /* the other styles' motion (rings, particles, the waterfall) is set
       per 25th of a second: moved on every other picture, from the newest
       spectrum */
    if (frame_no & 1) return;
    for (i = 0; i < VIZ_BANDS; i++) {
        long l = vis.level[i] * 4096 / (vis.nrows * 256L), p = vis.peak[i] * 4096 / (vis.nrows * 256L);
        bands[i] = l > 4096 ? 4096 : l < 0 ? 0 : (int)l;
        peaks[i] = p > 4096 ? 4096 : p < 0 ? 0 : (int)p;
    }
    viz_step(&viz, viz_ms, ps.state == PS_PLAYING, bands, peaks);
}

static void about(void)
{
    SDL_ShowSimpleMessageBox(SDL_MESSAGEBOX_INFORMATION, "About AmiWave",
        "AmiWave " AW_VERSION "\n\nInternet radio and MP3 player, from the Amiga.\n"
        "MP3 decoding: libmad. Radio directory: radio-browser.info.\n\n"
        "Right-click the window for the menu. Keys: Space play/pause, "
        "N / B next / previous, arrows seek and volume, V visualiser, "
        "C colours, P playlist, R radio, O open, U address, F favourite.", win);
}

/* ---- the main loop -------------------------------------------------------------- */

/* where the player and (phones) the list panel go in the window */
static void layout_from_window(void)
{
    int w, h, ww, wh;
    SDL_GetRendererOutputSize(ren, &w, &h);
    SDL_GetWindowSize(win, &ww, &wh);
    px_scale = ww ? (float)w / ww : 1;
    ui_scale = px_scale;
#ifdef __ANDROID__
    {   /* Android gives pixels: size the menus by the screen's density */
        float ddpi = 0;
        if (SDL_GetDisplayDPI(0, &ddpi, NULL, NULL) == 0 && ddpi > 0) ui_scale = ddpi / 160.0f;
        if (ui_scale < 1) ui_scale = 1;
    }
#endif
    main_dst.x = main_dst.y = 0;
    main_dst.w = w;
    main_dst.h = h;
    panel_dst.w = panel_dst.h = 0;
#ifdef AW_MOBILE
    {
        int top = 0, side = 0;
#ifdef AW_IOS
        /* round corners and the camera: keep clear of them */
        if (h > w) top = h * 55 / 1000; else side = w * 45 / 1000;
#endif
        main_dst.x = side;
        main_dst.y = top;
        main_dst.w = w - 2 * side;
        main_dst.h = h - top;
        if (!skin_mode && panel_on) {
            if (h > w) {        /* upright: the player on top, the list under it */
                int ph = main_dst.w * 56 / 100;
                if (ph > main_dst.h / 2) ph = main_dst.h / 2;
                panel_dst.x = main_dst.x; panel_dst.w = main_dst.w;
                panel_dst.y = main_dst.y + ph; panel_dst.h = main_dst.h - ph - (int)(10 * ui_scale);
                main_dst.h = ph;
            } else {            /* on its side: next to each other */
                int pw = main_dst.w * 58 / 100;
                panel_dst.x = main_dst.x + pw; panel_dst.w = main_dst.w - pw;
                panel_dst.y = main_dst.y; panel_dst.h = main_dst.h;
                main_dst.w = pw;
            }
        }
    }
#endif
    if (!skin_mode) {
        if (main_dst.w != lay.w || main_dst.h != lay.h) do_layout(main_dst.w, main_dst.h);
        app.w = ww; app.h = wh;
    }
}

/* the whole picture: player or skin, the panel, the menu */
static void render_frame(void)
{
    int w, h;
    struct RBuf rb;
    SDL_GetRendererOutputSize(ren, &w, &h);
    if (w != scr_w || h != scr_h) layout_from_window();
    if (!ensure_scr(w, h)) return;
    {
        const unsigned char *c = themes[app.theme].bg[0];
        if (skin_mode || panel_on || main_dst.w != w || main_dst.h != h)
            fill_scr(0xFF000000u | (uint32_t)c[0] << 16 | (uint32_t)c[1] << 8 | c[2]);
    }
    if (skin_mode) render_skin(); else render_hq();
    if (!skin_mode) panel_render();
    rb.px = scr; rb.w = w; rb.h = h; rb.cx0 = rb.cy0 = 0; rb.cx1 = rb.cy1 = 0;
    draw_overlays(&rb);
    SDL_UpdateTexture(tex, NULL, scr, w * 4);
    SDL_RenderClear(ren);
    SDL_RenderCopy(ren, tex, NULL, NULL);
    SDL_RenderPresent(ren);
}

static void title_update(void)
{
    static unsigned long seq = ~0UL;
    if (ps.seq != seq) {
        char t[AW_STR * 2], u[AW_STR * 4];
        seq = ps.seq;
        if (ps.title[0]) snprintf(t, sizeof(t), "AmiWave - %s", ps.title);
        else aw_strlcpy(t, "AmiWave", sizeof(t));
        aw_latin1_to_utf8(u, t, sizeof(u));
        SDL_SetWindowTitle(win, u);
        /* a file's title goes to the playlist */
        if (app.cur >= 0 && app.cur < pl.n && ps.title[0] && !ps.stream && aw_strnicmp(pl.it[app.cur].loc, "http", 4)) {
            if (ps.artist[0]) snprintf(pl.it[app.cur].name, sizeof(pl.it[0].name), "%s - %s", ps.artist, ps.title);
            else aw_strlcpy(pl.it[app.cur].name, ps.title, sizeof(pl.it[0].name));
        }
    }
}

/* ---- the pointer (mouse or finger), in the window's pixels ----------------- */

enum { CAP_NONE, CAP_MAIN, CAP_SKIN, CAP_PANEL };
static int capture, ptr_down, ptr_x0, ptr_y0, long_done;
static unsigned long ptr_t0;

static int in_rect(const SDL_Rect *r, int x, int y)
{
    return x >= r->x && x < r->x + r->w && y >= r->y && y < r->y + r->h;
}

static void cancel_press(void)
{
    pressed = hover_press = -1;
    sk_btn = 0;
    skw.pressed = 0;
    l_down = 0;
    capture = CAP_NONE;
}

static void pointer_down(int x, int y, int button)
{
    if (te_kind) {
        int r = te_hit(x, y);
        if (r) text_done(r == 1);
        return;
    }
    if (menu_open) {
        int r = menu_row_at(x, y);
        if (r >= 0 && mitems[r].id) menu_pick(mitems[r].id);
        else if (!menu_inside(x, y)) menu_open = 0;
        return;
    }
    if (button == SDL_BUTTON_RIGHT) { menu_show(x, y); return; }
    if (button != SDL_BUTTON_LEFT) return;
    ptr_down = 1; ptr_x0 = x; ptr_y0 = y; ptr_t0 = SDL_GetTicks(); long_done = 0;
    if (!skin_mode && panel_on && in_rect(&panel_dst, x, y)) {
        capture = CAP_PANEL;
        list_down(x - panel_dst.x, y - panel_dst.y);
    } else if (skin_mode) {
        int sx, sy;
        capture = CAP_SKIN;
        to_skin(x, y, &sx, &sy);
        skin_down(sx, sy, (SDL_GetModState() & KMOD_SHIFT) != 0);
    } else {
        capture = CAP_MAIN;
        main_down(x - main_dst.x, y - main_dst.y);
    }
}

static void pointer_move(int x, int y)
{
    if (menu_open) { menu_hot = menu_row_at(x, y); return; }
    if (capture == CAP_PANEL) list_move(x - panel_dst.x, y - panel_dst.y);
    else if (capture == CAP_SKIN || (skin_mode && !capture)) { int sx, sy; to_skin(x, y, &sx, &sy); skin_move(sx, sy); }
    else if (capture == CAP_MAIN) main_move(x - main_dst.x, y - main_dst.y);
}

static void pointer_up(int x, int y)
{
    ptr_down = 0;
    if (long_done) { long_done = 0; capture = CAP_NONE; return; }
    if (capture == CAP_PANEL) list_up(x - panel_dst.x, y - panel_dst.y);
    else if (capture == CAP_SKIN) { int sx, sy; to_skin(x, y, &sx, &sy); skin_up(sx, sy); }
    else if (capture == CAP_MAIN) main_up(x - main_dst.x, y - main_dst.y);
    capture = CAP_NONE;
}

/* phones: holding a finger still for half a second opens the menu */
static void check_long_press(void)
{
#ifdef AW_MOBILE
    int mx, my;
    if (!ptr_down || long_done || menu_open || te_kind || seeking || vol_drag || sk_drag || l_dragged) return;
    if (SDL_GetTicks() - ptr_t0 < 550) return;
    SDL_GetMouseState(&mx, &my);
    mx = (int)(mx * px_scale); my = (int)(my * px_scale);
    if (abs(mx - ptr_x0) > 14 * ui_scale || abs(my - ptr_y0) > 14 * ui_scale) return;
    cancel_press();
    long_done = 1;
    menu_show(ptr_x0, ptr_y0);
#endif
}

int main(int argc, char **argv)
{
    unsigned long next_tick;
    int i;
    (void)argc; (void)argv;
    SDL_SetHint(SDL_HINT_MOUSE_FOCUS_CLICKTHROUGH, "1");
    SDL_SetHint(SDL_HINT_WINDOWS_INTRESOURCE_ICON, "1");
    SDL_SetHint(SDL_HINT_WINDOWS_INTRESOURCE_ICON_SMALL, "1");
#ifdef AW_MOBILE
    SDL_SetHint(SDL_HINT_ORIENTATIONS, "Portrait LandscapeLeft LandscapeRight");
    SDL_SetHint(SDL_HINT_ANDROID_TRAP_BACK_BUTTON, "1");
    SDL_SetHint(SDL_HINT_ANDROID_BLOCK_ON_PAUSE, "0");          /* keeps playing in the background */
    SDL_SetHint("SDL_ANDROID_BLOCK_ON_PAUSE_PAUSEAUDIO", "0");
    SDL_SetHint(SDL_HINT_AUDIO_CATEGORY, "playback");            /* iOS: plays with the switch on silent */
    SDL_SetHint(SDL_HINT_IOS_HIDE_HOME_INDICATOR, "1");
    SDL_SetHint(SDL_HINT_TOUCH_MOUSE_EVENTS, "1");
#endif
    if (SDL_Init(SDL_INIT_VIDEO | SDL_INIT_AUDIO | SDL_INIT_TIMER) != 0) {
        fprintf(stderr, "SDL: %s\n", SDL_GetError());
        return 1;
    }
    prefs_load();
    srand(SDL_GetTicks() ^ 0x5a5a);
#ifdef AW_MOBILE
    panel_on = 1;
    {
        SDL_DisplayMode dm;
        int dw = 1080, dh = 1920;
        if (SDL_GetDesktopDisplayMode(0, &dm) == 0) { dw = dm.w; dh = dm.h; }
        win = SDL_CreateWindow("AmiWave", 0, 0, dw, dh, SDL_WINDOW_FULLSCREEN_DESKTOP | SDL_WINDOW_RESIZABLE | SDL_WINDOW_ALLOW_HIGHDPI);
    }
#else
    win = SDL_CreateWindow("AmiWave", app.x >= 0 ? app.x : SDL_WINDOWPOS_CENTERED, app.y >= 0 ? app.y : SDL_WINDOWPOS_CENTERED,
                           app.w, app.h, SDL_WINDOW_RESIZABLE | SDL_WINDOW_ALLOW_HIGHDPI);
#endif
    if (!win) { fprintf(stderr, "SDL: %s\n", SDL_GetError()); return 1; }
    SDL_SetWindowMinimumSize(win, 300, 150);
    ren = SDL_CreateRenderer(win, -1, SDL_RENDERER_ACCELERATED | SDL_RENDERER_PRESENTVSYNC);
    if (!ren) ren = SDL_CreateRenderer(win, -1, 0);
    if (!ren) { fprintf(stderr, "SDL: %s\n", SDL_GetError()); return 1; }
    SDL_SetHint(SDL_HINT_RENDER_SCALE_QUALITY, "1");
    SDL_SetWindowHitTest(win, skin_hit_test, NULL);
    SDL_EventState(SDL_DROPFILE, SDL_ENABLE);
    viz_init(&viz);
    vis_rate = 50;
    layout_from_window();
    player_init();
    player_volume(app.volume);
    eq_send();
    if (app.skin[0] && skin_load(app.skin)) apply_window_mode();
    else app.skin[0] = 0;
    {   /* files given to the program (or dropped on its icon) */
        int first = -1;
        for (i = 1; i < argc; i++) {
            int k;
            if (!strncmp(argv[i], "-psn_", 5)) continue;    /* old macOS Finder */
            k = pl_find(&pl, argv[i]);
            if (k < 0) { pl_add(&pl, argv[i], NULL); k = pl.n - 1; }
            if (first < 0) first = k;
        }
        if (first >= 0) play_index(first);
    }

    next_tick = SDL_GetTicks();
    fps_t = SDL_GetTicks();
    while (!quit) {
        SDL_Event e;
        long wait = (long)(next_tick - SDL_GetTicks());
        if (wait < 0) wait = 0;
        if (SDL_WaitEventTimeout(&e, (int)wait)) {
            do {
                Uint32 mwin = SDL_GetWindowID(win), lw = lwin ? SDL_GetWindowID(lwin) : 0;
                Uint32 wid = e.type == SDL_WINDOWEVENT ? e.window.windowID : e.type == SDL_MOUSEBUTTONDOWN || e.type == SDL_MOUSEBUTTONUP ? e.button.windowID :
                             e.type == SDL_MOUSEMOTION ? e.motion.windowID : e.type == SDL_MOUSEWHEEL ? e.wheel.windowID :
                             e.type == SDL_KEYDOWN ? e.key.windowID : e.type == SDL_DROPFILE ? e.drop.windowID : mwin;
                if (e.type == SDL_QUIT) { quit = 1; break; }
                if (e.type == SDL_APP_WILLENTERBACKGROUND) { prefs_save(); in_background = 1; continue; }
                if (e.type == SDL_APP_DIDENTERFOREGROUND) { in_background = 0; layout_from_window(); continue; }
                if (e.type == SDL_APP_TERMINATING) { prefs_save(); continue; }
                if (e.type == SDL_KEYDOWN && e.key.keysym.sym == SDLK_AC_BACK) {
                    /* Android's back: close what is open, or open the menu */
                    if (te_kind) text_done(0);
                    else if (menu_open && menu_page != MP_MAIN) { menu_page = MP_MAIN; menu_hot = -1; menu_build(); }
                    else if (menu_open) menu_open = 0;
                    else { int w, h; SDL_GetRendererOutputSize(ren, &w, &h); menu_show(w / 2, h / 3); }
                    continue;
                }
                if (lw && wid == lw) { list_event(&e); continue; }
                if (e.type == SDL_WINDOWEVENT) {
                    if (e.window.event == SDL_WINDOWEVENT_CLOSE) quit = 1;
                    if (e.window.event == SDL_WINDOWEVENT_SIZE_CHANGED) layout_from_window();
                    if (e.window.event == SDL_WINDOWEVENT_LEAVE && !ptr_down) { pressed = hover_press = -1; }
                    if (e.window.event == SDL_WINDOWEVENT_MOVED && !skin_mode) { app.x = e.window.data1; app.y = e.window.data2; }
                } else if (e.type == SDL_TEXTINPUT && te_kind) {
                    if (strlen(te_text) + strlen(e.text.text) < sizeof(te_text) - 1) strcat(te_text, e.text.text);
                } else if (e.type == SDL_KEYDOWN) {
                    SDL_Keycode k = e.key.keysym.sym;
                    int ctrl = (e.key.keysym.mod & (KMOD_CTRL | KMOD_GUI)) != 0;
                    if (te_kind) {
                        if (k == SDLK_RETURN || k == SDLK_KP_ENTER) text_done(1);
                        else if (k == SDLK_ESCAPE) text_done(0);
                        else if (k == SDLK_BACKSPACE && te_text[0]) {
                            long n = (long)strlen(te_text);
                            do n--; while (n > 0 && ((unsigned char)te_text[n] & 0xC0) == 0x80);
                            te_text[n] = 0;
                        } else if (k == SDLK_v && ctrl && SDL_HasClipboardText()) {
                            char *c = SDL_GetClipboardText();
                            if (c && strlen(te_text) + strlen(c) < sizeof(te_text) - 1) strcat(te_text, c);
                            SDL_free(c);
                        }
                        continue;
                    }
                    if (menu_open && k == SDLK_ESCAPE) { menu_open = 0; continue; }
                    if (panel_on && !skin_mode && (k == SDLK_DOWN || k == SDLK_UP || k == SDLK_RETURN || k == SDLK_DELETE) &&
                        (SDL_GetModState() & KMOD_ALT)) { list_key(k); continue; }
                    switch (k) {
                    case SDLK_SPACE: play_pause(); break;
                    case SDLK_n: next_track(1); break;
                    case SDLK_b: next_track(-1); break;
                    case SDLK_s: if (!ctrl) { app.shuffle = !app.shuffle; set_note(app.shuffle ? "Shuffle on" : "Shuffle off"); } break;
                    case SDLK_l: app.repeat = !app.repeat; set_note(app.repeat ? "Repeat on" : "Repeat off"); break;
                    case SDLK_v: set_mode(app.mode + ((e.key.keysym.mod & KMOD_SHIFT) ? -1 : 1)); break;
                    case SDLK_c: app.theme = (app.theme + 1) % NTHEMES; break;
                    case SDLK_p: if (lwin || panel_on) list_window_close(); else list_window_open(0); break;
                    case SDLK_r: list_window_open(1); break;
                    case SDLK_o: open_files(1); break;
                    case SDLK_u: text_entry(TE_URL, "Stream address (http:// or https://)"); break;
                    case SDLK_f: toggle_fav(); break;
                    case SDLK_q: if (ctrl) quit = 1; break;
                    case SDLK_UP: set_volume(app.volume + 4); break;
                    case SDLK_DOWN: set_volume(app.volume - 4); break;
                    case SDLK_RIGHT: case SDLK_LEFT:
                        if (ps.seekable && ps.duration_ms) {
                            long pm = (long)((unsigned long long)ps.elapsed_ms * 1000 / ps.duration_ms) + (k == SDLK_RIGHT ? 10000000L / (long)ps.duration_ms : -10000000L / (long)ps.duration_ms);
                            player_seek((int)(pm < 0 ? 0 : pm > 1000 ? 1000 : pm));
                        }
                        break;
                    default: break;
                    }
                } else if (e.type == SDL_MOUSEBUTTONDOWN) {
                    pointer_down((int)(e.button.x * px_scale), (int)(e.button.y * px_scale), e.button.button);
                } else if (e.type == SDL_MOUSEBUTTONUP && e.button.button == SDL_BUTTON_LEFT) {
                    pointer_up((int)(e.button.x * px_scale), (int)(e.button.y * px_scale));
                } else if (e.type == SDL_MOUSEMOTION) {
                    pointer_move((int)(e.motion.x * px_scale), (int)(e.motion.y * px_scale));
                } else if (e.type == SDL_MOUSEWHEEL) {
                    {
                        int mx, my;
                        SDL_GetMouseState(&mx, &my);
                        mx = (int)(mx * px_scale); my = (int)(my * px_scale);
                        if (skin_mode && app.skin_pl) {
                            int sx, sy, h;
                            struct SkinState s;
                            skin_state(&s);
                            to_skin(mx, my, &sx, &sy);
                            h = skinwin_hit(&skw, &s, sx, sy);
                            if (h == SKH_PL_LIST || h == SKH_PL_SCROLL) { sk_top -= e.wheel.y * 3; continue; }
                        }
                        if (!skin_mode && panel_on && in_rect(&panel_dst, mx, my)) { ltop -= e.wheel.y * 3; continue; }
                    }
                    set_volume(app.volume + e.wheel.y * 2);
                } else if (e.type == SDL_DROPFILE) {
                    int before = pl.n;
                    pl_add(&pl, e.drop.file, NULL);
                    SDL_free(e.drop.file);
                    list_save(&pl, "playlist.m3u");
                    if (ps.state != PS_PLAYING && before < pl.n) play_index(before);
                }
            } while (SDL_PollEvent(&e));
        }
        if ((long)(SDL_GetTicks() - next_tick) >= 0) {
            /* 50 pictures a second: the visualiser follows the music
               closely; the rest (notes, blinking) counts at 25 */
            next_tick += 20;
            if ((long)(SDL_GetTicks() - next_tick) > 200) next_tick = SDL_GetTicks() + 20;
            if (++frame_no & 1) tick++;
            player_get(&ps);
            if (ps.finished) {
                ps.finished = 0;
                if (app.shuffle && pl.n > 1) play_index(random_track());
                else if (app.cur + 1 < pl.n) play_index(app.cur + 1);
                else if (app.repeat && pl.n) play_index(0);
                else player_stop();
            }
            title_update();
            update_vis();
            radio_poll();
            check_long_press();
            if (!in_background) render_frame();
            if (lwin) list_render();
            fps_count++;
            if (SDL_GetTicks() - fps_t >= 1000) { fps = fps_count; fps_count = 0; fps_t = SDL_GetTicks(); }
        }
    }
    if (!skin_mode) SDL_GetWindowPosition(win, &app.x, &app.y);
    if (lwin) list_window_close();
    prefs_save();
    player_quit();
    SDL_Quit();
    return 0;
}
