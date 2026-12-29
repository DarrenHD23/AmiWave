/*
 * AmiWave - high-quality (32-bit, antialiased) main window picture for
 * RTG screens. Portable C: the GUI fills in an HQState and gets ARGB
 * pixels back; the static parts are cached between frames.
 */
#ifndef AW_HQRENDER_H
#define AW_HQRENDER_H

#include <stdint.h>
#include "viz.h"

enum { HQB_CLOSE, HQB_PREV, HQB_PLAY, HQB_NEXT, HQB_STAR, HQB_MODE, HQB_THEME, HQB_LIST, HQB_SHUF, HQB_REP, HQB_N };
enum { HQI_PLAY, HQI_PAUSE, HQI_STOP };

struct HQState {
    int w, h;
    int borderless;                 /* 3D frame, own close and grip        */

    const unsigned char (*grad)[3]; /* 5 colours, top to bottom            */
    const unsigned char *peak;
    const unsigned char (*bg)[3];   /* left, middle, right                 */

    int gx0, gy0, cols, rows, pitch, cell;
    int mode;                       /* 0 spectrum, 1 mirror, 2 scope       */
    const int *lit;                 /* rows lit per column                 */
    const int *peakrow;
    const short *scope;             /* 256 samples                         */
    struct Viz *viz;                /* Battery Buddy styles (mode >= 3)    */
    int viz_style, vx, vy, vw, vh;

    /* progress bar: pos 0..1000, -1 none, -2 live stream */
    int pb_x0, pb_x1, pb_y, pb_t, pb_pos;
    int status_x;                   /* 0: same as text_x                   */
    /* volume slider (vol_x1 == 0: none); vol 0..64 */
    int vol_x0, vol_x1, vol_y, vol_icon_x, vol_r, vol;

    int vis_off;                    /* draw no visualiser                  */
    /* in: the part that changes every frame; force_full redraws everything */
    int dyn_x, dyn_y, dyn_w, dyn_h, force_full;
    /* out: the rectangle that was redrawn (w = 0: nothing changed)        */
    int dirty_x, dirty_y, dirty_w, dirty_h;
    int dirty2_x, dirty2_y, dirty2_w, dirty2_h;   /* the status band, when only it changed */

    const char *title, *artist, *status;
    int artist_is_error;
    int text_x, title_y, artist_y, status_y, text_maxw, artist_maxw, status_maxw;
    int title_px, artist_px, status_px;
    int title_alt;            /* a title too long to fit: 1 shows its end ("...rest") */
    int title_scroll;         /* fast machines: a long title slides along smoothly instead */
    unsigned long title_ms;   /* the clock it slides by, in milliseconds */
    /* the decoder figures, lines split by '\n', right-aligned at perf_x */
    const char *perf;
    int perf_x, perf_y, perf_px, perf_maxw;
    int paused;                     /* "Paused" over the visualiser        */

    struct { int cx, cy, r, pressed; } btn[HQB_N];
    int play_icon;
    int fav;
    int mode_icon;
    int shuffle, repeat;            /* lit when on */

    /* out: more redrawn rectangles (the LED cells that changed) */
#define HQ_MAX_RECTS 40
    int nrects;
    struct { short x, y, w, h; } rects[HQ_MAX_RECTS];
};

/* Renders into px (w*h, 0xAARRGGBB). Returns 0 if out of memory. */
int  hq_render(struct HQState *st, uint32_t *px);
void hq_free(void);

#endif
