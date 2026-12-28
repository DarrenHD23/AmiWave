/*
 * AmiWave - the main window drawn with a Winamp 2.x skin: the player,
 * the equaliser and the playlist, one above the other, at 1x or 2x.
 * Portable C; main.c feeds it the state and the mouse.
 */
#ifndef AW_SKINWIN_H
#define AW_SKINWIN_H

#include <stdint.h>
#include "skin.h"
#include "viz.h"

#define SKW_W     275
#define SKW_MAINH 116
#define SKW_EQH   116
#define SKW_PLH   232
#define SKW_STH   14     /* our status line at the bottom */

/* the parts one can click */
enum {
    SKH_NONE = 0, SKH_DRAG,
    SKH_OPTIONS, SKH_MINIMIZE, SKH_SHADE, SKH_CLOSE,
    SKH_PREV, SKH_PLAY, SKH_PAUSE, SKH_STOP, SKH_NEXT, SKH_EJECT,
    SKH_SHUFFLE, SKH_REPEAT, SKH_EQBTN, SKH_PLBTN, SKH_ABOUT,
    SKH_VOLUME, SKH_BALANCE, SKH_POS, SKH_TIME, SKH_VIS,
    SKH_EQ_CLOSE, SKH_EQ_ON, SKH_EQ_AUTO, SKH_EQ_PRESETS, SKH_EQ_PRE,
    SKH_EQ_BAND0,               /* .. SKH_EQ_BAND0 + 9 */
    SKH_PL_CLOSE = SKH_EQ_BAND0 + 10, SKH_PL_LIST, SKH_PL_SCROLL,
    SKH_PL_ADD, SKH_PL_REM, SKH_PL_SEL, SKH_PL_MISC, SKH_PL_LISTBTN,
    SKH_PL_PREV, SKH_PL_PLAY, SKH_PL_PAUSE, SKH_PL_STOP, SKH_PL_NEXT, SKH_PL_EJECT,
    SKH_N
};

/* what to show; main.c fills it every frame */
struct SkinState {
    int state;              /* 0 stopped, 1 playing, 2 paused */
    long elapsed, total;    /* seconds; total 0: unknown */
    int remaining;          /* show the time left */
    const char *title;      /* scrolls in the marquee */
    int kbps, khz, stereo;  /* stereo: -1 unknown, 0 mono, 1 stereo */
    int volume;             /* 0..100 */
    int balance;            /* -100..100 */
    int pos;                /* 0..1000, -1: no position bar thumb (streams) */
    int shuffle, repeat;
    int show_eq, show_pl;
    int eq_on, eq_auto;
    int eq[10], pre;        /* -12..+12 dB */
    int vis_mode;           /* 0 analyser, 1 scope, 2 off, 3.. AmiWave's styles 1.. (SKV_STYLE) */
    struct Viz *viz;        /* for those styles: the visualiser's state */
    const short *wave;      /* and the recent samples (the oscilloscope style) */
    unsigned long vis_frame;    /* changes every frame they move */
    const int *bars;        /* 19 heights 0..16 */
    const int *peaks;       /* 19 heights 0..16, or NULL */
    const int *scope;       /* 76 values -8..8 */
    int blink;              /* the time blinks while paused: 1 shown */
    int active;             /* the window is active */
    /* the playlist */
    int pl_count, pl_cur, pl_sel, pl_top;
    const char *(*pl_name)(void *ctx, int i);
    long (*pl_len)(void *ctx, int i);   /* seconds or -1 */
    void *pl_ctx;
    long pl_total;          /* seconds, -1: unknown */
    const char *status;     /* the decoder figures, for the status line */
    unsigned long marquee_t;    /* ticks (25/s) since start, for the scrolling */
};

struct RFont;

struct SkinWin {
    const struct Skin *skin;
    int half;               /* the size in halves: 2 1x, 3 1.5x, 4 2x */
    int h1;                 /* height in skin pixels */
    uint32_t *fb;           /* the picture at the skin's size */
    int fbh;
    int pressed;            /* SKH_ being held, or 0 */
    int full;
    struct RFont *font;
    int font_px;
    unsigned long mq_hash;
    int mq_off;
};

#define SKV_STYLE 3          /* vis_mode of AmiWave's style 1 */

struct SkinRect { short x, y, w, h; };
#define SKW_MAX_RECTS 40

/* the window height in skin pixels for these settings */
int  skinwin_height(int show_eq, int show_pl);
/* (re)sets up; 0 when out of memory */
/* 1: at 1.5x and 2x the skin's pixel edges are rounded off and softened
   (Scale2x with the new corner pixels blended), 0: plain bigger pixels */
extern int skinwin_smooth;
int  skinwin_setup(struct SkinWin *w, const struct Skin *skin, int half, int show_eq, int show_pl);
void skinwin_free(struct SkinWin *w);
/* the window's size for n skin pixels at this size (half: 2, 3 or 4) */
#define SKW_SIZE(n, half) (((n) * (half) + 1) / 2)

/* draws a frame into dst (dw x dh, SKW_SIZE of the skin's size)
   and lists what changed, in dst's pixels; force: everything */
int  skinwin_draw(struct SkinWin *w, const struct SkinState *st, uint32_t *dst, int dw, int dh,
                  struct SkinRect *rects, int force);
/* what is at x, y (dst pixels) */
int  skinwin_hit(const struct SkinWin *w, const struct SkinState *st, int x, int y);
/* the value of a slider at x, y (dst pixels): volume/balance/pos 0..1000,
   EQ bands and the preamp -12..12, the playlist row, the list scroll top */
int  skinwin_value(const struct SkinWin *w, const struct SkinState *st, int what, int x, int y);
/* visible playlist rows */
int  skinwin_pl_rows(const struct SkinWin *w);

#endif
