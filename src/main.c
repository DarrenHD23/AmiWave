/*
 * AmiWave - streaming radio and MP3 player for AmigaOS 3.2
 *
 * Main window: a borderless, freely sizeable "LED wall" spectrum
 * analyser with the track title on top and round transport buttons,
 * modelled after the Battery Buddy music widget.
 */
#include <exec/types.h>
#include <exec/memory.h>
#include <dos/var.h>
#include <dos/dos.h>
#include <intuition/intuition.h>
#include <intuition/screens.h>
#include <graphics/gfxbase.h>
#include <graphics/gfx.h>
#include <graphics/rastport.h>
#include <graphics/text.h>
#include <graphics/view.h>
#include <graphics/gfxmacros.h>
#include <devices/timer.h>
#include <proto/timer.h>
#include <workbench/startup.h>
#include <libraries/diskfont.h>
#include <libraries/gadtools.h>

#include <proto/exec.h>
#include <proto/dos.h>
#include <libraries/asl.h>
#include <proto/asl.h>
#include <proto/intuition.h>
#include <proto/graphics.h>
#include <proto/diskfont.h>
#include <proto/gadtools.h>
#ifndef __mc68000__
#include <cybergraphx/cybergraphics.h>
#include <proto/cybergraphics.h>
#endif

#include <stdio.h>
#include <string.h>
#include <stdint.h>
#include <stdlib.h>
extern int src_rcvbuf_kb;          /* source.c: the TCP receive window, in KB */

#include "app.h"

#ifdef __amigaos4__
#define DeleteFile(n) Delete(n)     /* OS4's name for it */
#endif
#include "vis.h"
#include "tables.h"
#include "dspvis.h"
#include "dspmp3.h"
#include "ppcdecoder.h"
#include "armgfx.h"
#include "meter.h"
#include "mhi.h"
#include "hqrender.h"
#include "viz.h"
#include "skin.h"
#include "skinwin.h"
#include "paula2ahi.h"

#ifdef __mc68000__
long __oslibversion = 39;      /* auto-opened libraries: OS 3.0+ */
#endif

static const char version[] __attribute__((used)) = AW_VERSTAG("AmiWave") AW_BUILD;
#ifdef __amigaos4__
/* AmigaOS 4 gives at least this much stack, however it is started (the
   icon's 32 KB or the Shell's setting) */
static const char stack_cookie[] __attribute__((used)) = "$STACK:262144";
#endif

struct App app;

/* ------------------------------------------------------------------ */
/* themes                                                               */
/* ------------------------------------------------------------------ */

#define GRAD_PENS 16
#define BG_PENS   12

struct Theme {
    const char *name;
    UBYTE grad[5][3];        /* top ... bottom of the LED wall */
    UBYTE peak[3];
    UBYTE bg[3][3];          /* left, middle, right */
};

static const struct Theme themes[] = {
    { "Sunset",
      { {0x4c,0xd4,0xea}, {0x55,0x78,0xea}, {0x96,0x4e,0xe2}, {0xdc,0x4a,0xcc}, {0xff,0x48,0x98} },
      {0xff,0xdc,0xcc},
      { {0x0c,0x0e,0x1c}, {0x2c,0x12,0x2c}, {0x9a,0x2c,0x22} } },
    { "Ocean",
      { {0xb0,0xff,0xec}, {0x30,0xd8,0xd0}, {0x18,0x98,0xd8}, {0x18,0x58,0xc8}, {0x28,0x2c,0xa8} },
      {0xff,0xff,0xff},
      { {0x04,0x0a,0x18}, {0x06,0x1c,0x30}, {0x0c,0x40,0x5c} } },
    { "Fire",
      { {0xff,0xf4,0x80}, {0xff,0xc0,0x30}, {0xff,0x78,0x18}, {0xe0,0x30,0x20}, {0x90,0x10,0x30} },
      {0xff,0xff,0xe0},
      { {0x10,0x06,0x06}, {0x28,0x0c,0x08}, {0x5a,0x1c,0x0a} } },
    { "Amiga",
      { {0xff,0xff,0xff}, {0xff,0xaa,0x22}, {0xff,0x88,0x00}, {0x33,0x77,0xcc}, {0x00,0x55,0xaa} },
      {0xff,0xff,0xff},
      { {0x00,0x0c,0x22}, {0x00,0x22,0x55}, {0x00,0x44,0x88} } },
};
#define NTHEMES (int)(sizeof(themes) / sizeof(themes[0]))

static LONG pen_grad[GRAD_PENS], pen_bg[BG_PENS];
static LONG pen_peak, pen_white, pen_black, pen_ring, pen_star, pen_dim, pen_frame;
static BOOL pens_ok;
#define NPAL (GRAD_PENS + BG_PENS + 4)
static LONG pal_pen[NPAL];
static UBYTE pal_rgb[NPAL][3];
static int npal;

/* ------------------------------------------------------------------ */
/* window and rendering state                                           */
/* ------------------------------------------------------------------ */

enum { B_CLOSE, B_PREV, B_PLAY, B_NEXT, B_STAR, B_MODE, B_THEME, B_LIST, B_SHUF, B_REP, NBUTTONS };
enum { MODE_SPECTRUM, MODE_MIRROR, MODE_SCOPE, MODE_BB, NMODES = MODE_BB + VIZ_STYLES - 1 };
#define IS_BB(m)  ((m) >= MODE_BB)
#define BB_STYLE(m) ((m) - MODE_BB + 1)      /* viz.c style 1..18 */

struct Btn { WORD cx, cy, r; };

static struct {
    WORD w, h;
    WORD gx0, gy0, gx1, gy1;
    WORD cols, rows, pitch, cell;
    struct Btn btn[NBUTTONS];
    WORD size_x, size_y;     /* resize handle area (from here to corner) */
    WORD vx, vy, vw, vh;     /* Battery Buddy visualiser area */
    WORD pb_x0, pb_x1, pb_y, pb_t;   /* progress bar */
    WORD status_x, status_y, status_w, status_px;   /* the status text, one or two lines */
    WORD line_y;                                    /* the line above it */
    WORD vol_x0, vol_x1, vol_icon_x, vol_r;          /* volume slider, on the seek bar's line */
    WORD text_x, title_y, title_px, artist_y, artist_px;
} lay;

static struct Viz viz;
static ULONG viz_ms;
static int seeking = 0, seek_pm, seek_show;
static int vol_drag = 0, vol_before_mute = 48;

static struct BitMap *offbm;
static struct RastPort offrp;
static struct AreaInfo areainfo;
static WORD areabuf[600];
static struct TmpRas tmpras;
static PLANEPTR tmpraster;
static WORD tmpw, tmph;

static struct TextFont *font_title, *font_artist, *font_small;
static WORD font_for_h;

static struct VisState vis;

/* content area of the window (inside the borders in standard style) */
#define CX0 (app.win->BorderLeft)
#define CY0 (app.win->BorderTop)
#define CW  (app.win->Width - app.win->BorderLeft - app.win->BorderRight)
#define CH  (app.win->Height - app.win->BorderTop - app.win->BorderBottom)

/* RTG: 32-bit antialiased drawing through cybergraphics.library */
struct Library *CyberGfxBase = NULL;
#ifdef __amigaos4__
struct CyberGfxIFace *ICyberGfx = NULL;
#endif

/* menu items that only work on classic 68k machines */
#ifdef AW_NO_PPC
#define ONLY_PPC NM_ITEMDISABLED
#else
#define ONLY_PPC 0
#endif
#ifdef __mc68000__
#define ONLY_68K 0               /* MHI drivers are 68k libraries */
#else
#define ONLY_68K NM_ITEMDISABLED
#endif
#ifdef AW_NO_DSP
#define ONLY_DSP NM_ITEMDISABLED
#else
#define ONLY_DSP 0
#endif
static BOOL hq_active;
static uint32_t *hq_fb;
static int hq_force_full = 1;   /* next HQ frame: redraw the whole window */
static struct PPCGfx *ppc_gfx;  /* smooth drawing on the PowerPC, when open */
static struct AWMeter *meter;   /* for DSPMonitor, ARMMonitor and DSP Fractal */
static int beat_heard;          /* some Fractal listens to the beat */
static int dsp_guest;           /* DSP Fractal runs: the DSP is lent to it, the visualiser uses the CPU */
static struct ARMGfx *arm_gfx;  /* smooth drawing on the ZZ9000's ARM, when open */
static BOOL arm_failed, arm_scr_ok;
static struct Window *arm_win;
static BOOL ppc_gfx_failed;     /* don't keep retrying */
static LONG hq_fb_size;
static BOOL reopen_pending;
static int skin_mode;           /* the main window shows a Winamp skin */
static int sk_vis;              /* the skin's visualiser: SkinState.vis_mode */
static const char *start_fail;  /* why AmiWave couldn't start */
static int reopen_failed;
static void dbg(const char *what);
static void skin_scan(void);
static BOOL skin_wanted(void);
static int random_track(void);
static char wintitle[AW_STR + 16];
static ULONG last_vis_seq, ticks_since_vis, tick_count, idle_ticks;

/* ---- timing readout: where the GUI's time goes ---- */
__typeof__(TimerBase) TimerBase;
#ifdef __amigaos4__
__typeof__(ITimer) ITimer;
#endif
static ULONG eclock_freq;
static ULONG t_acc_draw, t_acc_copy, t_acc_fft, t_frames, t_window_start;   /* E-clock ticks */
static ULONG t_draw_us, t_copy_us, t_fft_us, t_fps, t_load;                  /* last second */
static int dsp_busy_pct = -1;           /* the DSP decoder's busy meter */
static const char *copy_path = "";      /* how frames reach the screen: " direct", " P96", "" */

static ULONG eclock(void)
{
    struct EClockVal ev;
    if (!TimerBase) return 0;
    eclock_freq = ReadEClock(&ev);
    return ev.ev_lo;
}

/* a clock in milliseconds, for the sliding title */
static ULONG gui_ms(void)
{
    static ULONG last, ms;
    static unsigned long long acc;
    ULONG now = eclock();
    if (!eclock_freq) return tick_count * 40;
    acc += (ULONG)(now - last);
    last = now;
    if (acc >= eclock_freq * 2ULL) acc = 0;        /* first call, or a long gap */
    ms += (ULONG)(acc * 1000 / eclock_freq);
    acc -= (unsigned long long)(ULONG)(acc * 1000 / eclock_freq) * eclock_freq / 1000;
    return ms;
}

/* a long title slides smoothly where the CPU has time for it: OS4, MorphOS,
   AROS, Emu68, and drawing on a PowerPC or the ZZ9000's ARM. A plain 68k
   shows its end now and then instead (every move redraws the text). */
static int paula2ahi_failed;     /* chosen, but it could not be turned on at the start */
static int paula2ahi;            /* menu: dsp3210mpeg's Paula sound played through AHI */
static int log_win;                 /* menu: Show log window */
static int title_move = 1;      /* menu: long titles slide (or jump to their end) */

static int title_slides(void)
{
    if (!title_move) return 0;
#if defined(__amigaos4__) || defined(__MORPHOS__) || defined(__AROS__) || defined(AW_EMU68)
    return 1;
#else
    return (ppc_gfx && app.ppcgfx) || (arm_gfx && app.armgfx && arm_scr_ok);
#endif
}

static ULONG ticks_us(ULONG ticks)
{
    return eclock_freq ? (ULONG)((unsigned long long)ticks * 1000000UL / eclock_freq) : 0;
}

/* called once per tick: after a second, turns the sums into averages */
static void timing_roll(void)
{
    ULONG now = eclock(), span = now - t_window_start;
    if (!eclock_freq || span < eclock_freq) return;
    if (t_frames) {
        t_draw_us = ticks_us(t_acc_draw) / t_frames;
        t_copy_us = ticks_us(t_acc_copy) / t_frames;
    } else t_draw_us = t_copy_us = 0;
    t_fft_us = ticks_us(t_acc_fft) / 25;
    t_fps = (ULONG)((unsigned long long)t_frames * eclock_freq / span);
    t_load = (ULONG)((unsigned long long)(t_acc_draw + t_acc_copy + t_acc_fft) * 100 / span);
    t_acc_draw = t_acc_copy = t_acc_fft = t_frames = 0;
    t_window_start = now;
}

static void fmt_ms(char *d, ULONG us)
{
    sprintf(d, "%lu.%lu", (unsigned long)(us / 1000), (unsigned long)(us % 1000 / 100));
}
static short vis_window[VIS_SAMPLES];

static struct MsgPort *timerport;
static struct timerequest *timereq;
static BOOL timer_pending;

/* what is shown (copied from the player under its lock) */
static char disp_title[AW_STR], disp_artist[AW_STR], disp_msg[AW_STR];
static char disp_title_w[AW_STR], disp_artist_w[AW_STR];   /* Cyrillic kept: the smooth picture's */
static int  disp_state;
static ULONG disp_duration;
static BOOL disp_seekable;
static ULONG disp_elapsed, disp_bitrate, disp_rate;
static BOOL disp_stream;
static char disp_decoder[32];
static char disp_mhi_note[64];
static char disp_mhi_times[100];
static ULONG gui_stall;                 /* the longest gap between GUI ticks lately, 1/50 s */

static int pressed = -1, hover_press = -1;
static int dragging, resizing;
static WORD drag_mx, drag_my, drag_wx, drag_wy, drag_ww, drag_wh;
static BOOL quit;
static int decoder_note;     /* frames left to show the decoder choice */
static char dsp_note[80];    /* shown with decoder_note */
static WORD snap_x = -1, snap_y, snap_w, snap_h;    /* Snapshot windows: where it opens, for good */
static void snapshot_windows(void);
static int dsp_results, dsp_rate;   /* DSP answers counted / last second */
static ULONG dsp_second;

/* ------------------------------------------------------------------ */

static LONG getpen(const UBYTE *c)
{
    struct ColorMap *cm = app.scr->ViewPort.ColorMap;
    return ObtainBestPen(cm, c[0] * 0x01010101UL, c[1] * 0x01010101UL, c[2] * 0x01010101UL,
                         OBP_Precision, PRECISION_IMAGE, TAG_DONE);
}

static void mix(UBYTE *out, const UBYTE *a, const UBYTE *b, int num, int den)
{
    int i;
    for (i = 0; i < 3; i++) out[i] = a[i] + ((b[i] - a[i]) * num) / den;
}

static void release_pens(void)
{
    struct ColorMap *cm;
    int i;
    if (!pens_ok) return;
    cm = app.scr->ViewPort.ColorMap;
    for (i = 0; i < GRAD_PENS; i++) ReleasePen(cm, pen_grad[i]);
    for (i = 0; i < BG_PENS; i++) ReleasePen(cm, pen_bg[i]);
    ReleasePen(cm, pen_peak);
    ReleasePen(cm, pen_white);
    ReleasePen(cm, pen_black);
    ReleasePen(cm, pen_ring);
    ReleasePen(cm, pen_star);
    ReleasePen(cm, pen_dim);
    ReleasePen(cm, pen_frame);
    pens_ok = FALSE;
}

static void obtain_pens(void)
{
    const struct Theme *t = &themes[app.theme];
    UBYTE c[3];
    static const UBYTE white[3] = {0xff, 0xf8, 0xf4}, black[3] = {0x08, 0x06, 0x10},
                       ring[3] = {0xd8, 0xc8, 0xe0}, star[3] = {0xff, 0x9c, 0x1c},
                       dim[3] = {0x90, 0x88, 0xa0}, frame[3] = {0x50, 0x58, 0x70};
    int i;

    release_pens();
    for (i = 0; i < GRAD_PENS; i++) {
        /* 5 stops spread over GRAD_PENS entries */
        int pos = i * 4 * 64 / (GRAD_PENS - 1);
        int seg = pos / 64;
        if (seg > 3) seg = 3;
        mix(c, t->grad[seg], t->grad[seg + 1], pos - seg * 64, 64);
        pen_grad[i] = getpen(c);
    }
    for (i = 0; i < BG_PENS; i++) {
        int half = BG_PENS / 2;
        if (i < half) mix(c, t->bg[0], t->bg[1], i, half);
        else mix(c, t->bg[1], t->bg[2], i - half, BG_PENS - half - 1);
        pen_bg[i] = getpen(c);
    }
    pen_peak = getpen(t->peak);
    pen_white = getpen(white);
    pen_black = getpen(black);
    pen_ring = getpen(ring);
    pen_star = getpen(star);
    pen_dim = getpen(dim);
    pen_frame = getpen(frame);
    /* what the Battery Buddy styles may pick from */
    npal = 0;
    for (i = 0; i < GRAD_PENS; i++) {
        int pos = i * 4 * 64 / (GRAD_PENS - 1), seg = pos / 64;
        if (seg > 3) seg = 3;
        pal_pen[npal] = pen_grad[i];
        mix(pal_rgb[npal], t->grad[seg], t->grad[seg + 1], pos - seg * 64, 64);
        npal++;
    }
    for (i = 0; i < BG_PENS; i++) {
        int half = BG_PENS / 2;
        pal_pen[npal] = pen_bg[i];
        if (i < half) mix(pal_rgb[npal], t->bg[0], t->bg[1], i, half);
        else mix(pal_rgb[npal], t->bg[1], t->bg[2], i - half, BG_PENS - half - 1);
        npal++;
    }
    pal_pen[npal] = pen_white; memcpy(pal_rgb[npal++], white, 3);
    pal_pen[npal] = pen_peak; memcpy(pal_rgb[npal++], t->peak, 3);
    pal_pen[npal] = pen_dim; memcpy(pal_rgb[npal++], dim, 3);
    pal_pen[npal] = pen_frame; memcpy(pal_rgb[npal++], frame, 3);
    pens_ok = TRUE;
}

/* ------------------------------------------------------------------ */
/* layout, fonts, offscreen buffer                                      */
/* ------------------------------------------------------------------ */

static struct TextFont *open_font(const char *name, WORD size, UBYTE style)
{
    struct TextAttr ta;
    struct TextFont *f;
    ta.ta_Name = (STRPTR)name;
    ta.ta_YSize = size;
    ta.ta_Style = style;
    ta.ta_Flags = 0;
    f = OpenDiskFont(&ta);
    if (!f) {
        ta.ta_Name = (STRPTR)"topaz.font";
        ta.ta_YSize = 8;
        ta.ta_Style = 0;
        f = OpenFont(&ta);
    }
    return f;
}

static void close_fonts(void)
{
    if (font_title) CloseFont(font_title);
    if (font_artist) CloseFont(font_artist);
    if (font_small) CloseFont(font_small);
    font_title = font_artist = font_small = NULL;
}

static void setup_fonts(void)
{
    WORD h = lay.h;
    if (font_title && font_for_h == h) return;
    close_fonts();
    font_title = open_font("helvetica.font", h / 9 < 11 ? 11 : h / 9, FSF_BOLD);
    font_artist = open_font("helvetica.font", h / 14 < 9 ? 9 : h / 14, 0);
    font_small = open_font("helvetica.font", h / 17 < 9 ? 9 : h / 17, 0);
    font_for_h = h;
}

/* the LED wall needs one bar per column; the Battery Buddy styles use 32 */
static void setup_vis(void)
{
    if (skin_mode) vis_setup(&vis, VIZ_BANDS, 64);    /* the skin's 19 bars come from these */
    else if (IS_BB(app.mode)) vis_setup(&vis, VIZ_BANDS, 64);
    else vis_setup(&vis, lay.cols, lay.rows);
}

/*
 * Layout "A": a header with the title and artist on the left and the icon
 * row on the right; the visualiser across the full width below it, with
 * nothing drawn over it; one control row at the bottom with the transport
 * buttons, then the seek bar and the status line. (Now: the seek bar and
 * volume, the transport buttons in the middle, a line, and the status text
 * under it on up to two lines.)
 */
static void do_layout(void)
{
    WORD w = CW, h = CH;
    WORD gh, gw, m, ir, sp, r, cy, bx, right;
    int i;
    BOOL bl = app.winstyle == WS_BORDERLESS;

    lay.w = w;
    lay.h = h;
    m = w * 4 / 100;
    if (bl && m < h / 30 + 4) m = h / 30 + 4;        /* clear of the 3D bevel */

    /* header: icons in a row at the top right (close button last when borderless) */
    ir = h * 55 / 1000;
    sp = h * 14 / 100;
    right = w - m - ir;
    if (bl) {
        /* the close gadget's box (62% of r across each way) close to the
           bevel; the four icons stay where they were */
        lay.btn[B_CLOSE].r = ir * 13 / 10;
        lay.btn[B_CLOSE].cx = w - h / 30 - 6 - lay.btn[B_CLOSE].r * 62 / 100;
        if (lay.btn[B_CLOSE].cx < right) lay.btn[B_CLOSE].cx = right;
        lay.btn[B_CLOSE].cy = h * 11 / 100;
        right -= sp + ir * 3 / 10;
    } else {
        lay.btn[B_CLOSE].cx = -10000; lay.btn[B_CLOSE].cy = 0; lay.btn[B_CLOSE].r = 0;
    }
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

    /* the visualiser: its own band, full width */
    lay.vx = m;
    lay.vy = h * 30 / 100;
    lay.vw = w - 2 * m;
    lay.vh = h * 64 / 100 - lay.vy;
    lay.gx0 = lay.vx;
    lay.gx1 = lay.vx + lay.vw;
    lay.gy0 = lay.vy;
    lay.gy1 = lay.vy + lay.vh;
    gh = lay.gy1 - lay.gy0;
    gw = lay.gx1 - lay.gx0;
    lay.pitch = gh / 10;
    if (lay.pitch < 4) lay.pitch = 4;
    lay.rows = gh / lay.pitch;
    lay.cols = gw / lay.pitch;
    if (lay.cols > VIS_MAX_BARS) {
        /* a wide window: bigger cells, and so fewer rows, so the wall stays
           in its band (above it, it ran under the title and every frame
           had to be redrawn whole) */
        lay.cols = VIS_MAX_BARS;
        lay.pitch = gw / lay.cols;
        lay.rows = gh / lay.pitch;
        if (lay.rows < 4) {         /* very wide and low: narrower cells instead */
            lay.rows = 4;
            lay.pitch = gh / 4 < 4 ? 4 : gh / 4;
        }
    }
    lay.cell = lay.pitch - (lay.pitch / 5 < 1 ? 1 : lay.pitch / 5);
    lay.gx0 += (gw - lay.cols * lay.pitch) / 2;
    lay.gy0 = lay.gy1 - lay.rows * lay.pitch;

    /* below the visualiser: the seek bar with the volume on its right,
       the transport buttons in the middle, then a line and the status
       text under it (two lines when it doesn't fit on one) */
    right = bl ? w - m - h * 10 / 100 : w - m;      /* the resize grip has the corner */
    lay.vol_r = h * 4 / 100 < 5 ? 5 : h * 4 / 100;
    lay.vol_x1 = right;
    lay.vol_x0 = right - (w * 20 / 100 > h * 45 / 100 ? h * 45 / 100 : w * 20 / 100);
    lay.vol_icon_x = lay.vol_x0 - lay.vol_r * 2 - h * 2 / 100;
    lay.pb_x0 = m;
    lay.pb_x1 = lay.vol_icon_x - lay.vol_r - h * 5 / 100;
    lay.pb_y = h * 690 / 1000;
    lay.pb_t = h / 70 < 3 ? 3 : h / 70;
    r = h * 55 / 1000;
    cy = h * 785 / 1000;          /* clear of the seek knob above */
    lay.btn[B_PLAY].cx = w / 2;                lay.btn[B_PLAY].cy = cy; lay.btn[B_PLAY].r = r;
    lay.btn[B_PREV].cx = w / 2 - r * 23 / 10;  lay.btn[B_PREV].cy = cy; lay.btn[B_PREV].r = r;
    lay.btn[B_NEXT].cx = w / 2 + r * 23 / 10;  lay.btn[B_NEXT].cy = cy; lay.btn[B_NEXT].r = r;
    /* shuffle and repeat: at the left, on the same line */
    lay.btn[B_SHUF].r = lay.btn[B_REP].r = r * 8 / 10;
    lay.btn[B_SHUF].cx = m + r * 8 / 10;       lay.btn[B_SHUF].cy = cy;
    lay.btn[B_REP].cx = m + r * 8 / 10 * 3 + r / 3; lay.btn[B_REP].cy = cy;
    (void)bx;
    lay.status_x = m;
    lay.status_px = h * 6 / 100;
    lay.status_y = h * 865 / 1000;
    lay.status_w = (bl ? w - m - h * 12 / 100 : w - m) - m;
    lay.line_y = h * 848 / 1000;

    lay.size_x = w - h * 12 / 100;
    lay.size_y = h - h * 12 / 100;
    if (!bl) lay.size_x = lay.size_y = 32000;   /* Intuition's size gadget does this */

    setup_vis();
    setup_fonts();
}

static void free_offscreen(void)
{
    if (tmpraster) { FreeRaster(tmpraster, tmpw, tmph); tmpraster = NULL; }
    if (offbm) { WaitBlit(); FreeBitMap(offbm); offbm = NULL; }
}

static BOOL alloc_offscreen(void)
{
    WORD w = CW, h = CH;
    struct BitMap *friend = app.win->RPort->BitMap;
    ULONG depth = GetBitMapAttr(friend, BMA_DEPTH);

    free_offscreen();
    offbm = AllocBitMap(w, h, depth, BMF_MINPLANES, friend);
    if (!offbm) offbm = AllocBitMap(w, h, depth, 0, NULL);
    if (!offbm) return FALSE;
    InitRastPort(&offrp);
    offrp.BitMap = offbm;

    tmpw = w; tmph = h;
    tmpraster = AllocRaster(w, h);
    if (!tmpraster) return FALSE;
    InitTmpRas(&tmpras, tmpraster, RASSIZE(w, h));
    InitArea(&areainfo, areabuf, sizeof(areabuf) / 5);
    offrp.TmpRas = &tmpras;
    offrp.AreaInfo = &areainfo;
    return TRUE;
}

/* ------------------------------------------------------------------ */
/* drawing primitives                                                   */
/* ------------------------------------------------------------------ */

static struct RastPort *rp = &offrp;

static void box(LONG pen, WORD x0, WORD y0, WORD x1, WORD y1)
{
    if (x1 < x0 || y1 < y0) return;
    if (x0 < 0) x0 = 0;
    if (y0 < 0) y0 = 0;
    if (x1 >= lay.w) x1 = lay.w - 1;
    if (y1 >= lay.h) y1 = lay.h - 1;
    if (x1 < x0 || y1 < y0) return;
    SetAPen(rp, pen);
    RectFill(rp, x0, y0, x1, y1);
}

static void disc(LONG pen, WORD cx, WORD cy, WORD r)
{
    if (r < 1) return;
    SetAPen(rp, pen);
    SetOPen(rp, pen);
    AreaEllipse(rp, cx, cy, r, r);
    AreaEnd(rp);
    BNDRYOFF(rp);
}

static void ring(LONG pen, WORD cx, WORD cy, WORD r, WORD thick)
{
    WORD i;
    SetAPen(rp, pen);
    for (i = 0; i < thick; i++) DrawEllipse(rp, cx, cy, r - i, r - i);
}

static void poly(LONG pen, const WORD *pts, int n)
{
    int i;
    SetAPen(rp, pen);
    SetOPen(rp, pen);
    AreaMove(rp, pts[0], pts[1]);
    for (i = 1; i < n; i++) AreaDraw(rp, pts[i * 2], pts[i * 2 + 1]);
    AreaEnd(rp);
    BNDRYOFF(rp);
}

static void line(LONG pen, WORD x0, WORD y0, WORD x1, WORD y1)
{
    SetAPen(rp, pen);
    Move(rp, x0, y0);
    Draw(rp, x1, y1);
}

static void thick_line(LONG pen, WORD x0, WORD y0, WORD x1, WORD y1, WORD t)
{
    WORD i, o = t / 2;
    for (i = 0; i < t; i++) {
        line(pen, x0 + i - o, y0, x1 + i - o, y1);
        line(pen, x0, y0 + i - o, x1, y1 + i - o);
    }
}

/* text clipped to a width, with a soft drop shadow */
static void text_shadow(struct TextFont *f, const char *s, WORD x, WORD y, WORD maxw, LONG pen)
{
    struct TextExtent te;
    LONG len = strlen(s), fit;
    if (!f || !len) return;
    SetFont(rp, f);
    SetSoftStyle(rp, (f == font_title && !(f->tf_Style & FSF_BOLD)) ? FSF_BOLD : 0, FSF_BOLD);
    fit = TextFit(rp, (STRPTR)s, len, &te, NULL, 1, maxw, 32767);
    if (fit <= 0) return;
    SetDrMd(rp, JAM1);
    SetAPen(rp, pen_black);
    Move(rp, x + 2, y + f->tf_Baseline + 2);
    Text(rp, (STRPTR)s, fit);
    SetAPen(rp, pen);
    Move(rp, x, y + f->tf_Baseline);
    Text(rp, (STRPTR)s, fit);
}

/* ------------------------------------------------------------------ */
/* the picture                                                          */
/* ------------------------------------------------------------------ */

static LONG row_pen(int row_from_top, int rows)
{
    int i = rows > 1 ? row_from_top * (GRAD_PENS - 1) / (rows - 1) : 0;
    return pen_grad[i];
}

static void draw_background(void)
{
    int i;
    WORD w = lay.w, h = lay.h;
    for (i = 0; i < BG_PENS; i++) {
        WORD x0 = w * i / BG_PENS, x1 = w * (i + 1) / BG_PENS - 1;
        box(pen_bg[i], x0, 0, x1, h - 1);
    }
    /* square window, raised 3D bevel */
    if (app.winstyle == WS_BORDERLESS) {
        WORD bw = h / 70 < 2 ? 2 : h / 70;
        for (i = 0; i < bw; i++) {
            LONG lt = i == 0 ? pen_white : pen_ring, dk = i == 0 ? pen_black : pen_frame;
            SetAPen(rp, lt);
            Move(rp, i, h - 1 - i); Draw(rp, i, i); Draw(rp, w - 1 - i, i);
            SetAPen(rp, dk);
            Move(rp, w - 1 - i, i + 1); Draw(rp, w - 1 - i, h - 1 - i); Draw(rp, i + 1, h - 1 - i);
        }
    }
}

static void cell(int col, int row_from_top, LONG pen)
{
    WORD x = lay.gx0 + col * lay.pitch, y = lay.gy0 + row_from_top * lay.pitch;
    box(pen, x, y, x + lay.cell - 1, y + lay.cell - 1);
}

static void draw_leds(void)
{
    int c, r, rows = lay.rows;

    if (app.mode == MODE_SCOPE) {
        int mid = rows / 2;
        for (c = 0; c < lay.cols; c++) {
            LONG v = vis_window[c * VIS_SAMPLES / lay.cols];
            int h = (int)(v * (rows / 2) / 26000);
            int a = h < 0 ? mid : mid - h, b = h < 0 ? mid - h : mid;
            if (a < 0) a = 0;
            if (b > rows - 1) b = rows - 1;
            for (r = a; r <= b; r++) cell(c, r, row_pen(r, rows));
        }
        return;
    }

    for (c = 0; c < lay.cols; c++) {
        int lit = vis_bar_rows(&vis, c);
        int pk = vis_peak_row(&vis, c);
        if (lit > rows) lit = rows;
        if (app.mode == MODE_MIRROR) {
            int mid = rows / 2, half = (lit + 1) / 2;
            for (r = mid - half; r < mid + half; r++)
                if (r >= 0 && r < rows) cell(c, r, row_pen(r, rows));
        } else {
            for (r = rows - lit; r < rows; r++) cell(c, r, row_pen(r, rows));
            if (pk > lit && pk <= rows) {
                /* peak cap: a thin bar on top of the peak cell */
                WORD x = lay.gx0 + c * lay.pitch;
                WORD y = lay.gy0 + (rows - pk) * lay.pitch;
                WORD t = lay.cell / 3 < 1 ? 1 : lay.cell / 3;
                box(pen_peak, x, y, x + lay.cell - 1, y + t - 1);
            }
        }
    }
}

/* ---- the Battery Buddy styles on pens ---- */

static LONG nearest_pen(uint32_t c, int a)
{
    int r = (c >> 16) & 255, g = (c >> 8) & 255, b = c & 255, i, best = 0;
    LONG bd = 0x7fffffff;
    if (a < 250) {
        /* blend towards the middle of the background */
        const UBYTE *m = pal_rgb[GRAD_PENS + BG_PENS / 2];
        r = (r * a + m[0] * (255 - a)) / 255;
        g = (g * a + m[1] * (255 - a)) / 255;
        b = (b * a + m[2] * (255 - a)) / 255;
    }
    for (i = 0; i < npal; i++) {
        LONG dr = r - pal_rgb[i][0], dg = g - pal_rgb[i][1], db = b - pal_rgb[i][2];
        LONG d = dr * dr * 3 + dg * dg * 4 + db * db * 2;
        if (d < bd) { bd = d; best = i; }
    }
    return pal_pen[best];
}

/* the classic renderer has no clipping: shapes must stay inside */
static BOOL inside(LONG x0, LONG y0, LONG x1, LONG y1)
{
    return x0 >= 0 && y0 >= 0 && x1 < lay.w && y1 < lay.h;
}

static void pc_rect(void *c, int x0, int y0, int x1, int y1, uint32_t col, int a)
{
    if (a < 40) return;
    box(nearest_pen(col, a), x0 / VIZ_FX, y0 / VIZ_FX, (x1 - 1) / VIZ_FX, (y1 - 1) / VIZ_FX);
}
static void pc_rrect(void *c, int x0, int y0, int x1, int y1, int r, uint32_t col, int a)
{
    pc_rect(c, x0, y0, x1, y1, col, a);
}
static void pc_disc(void *c, int x, int y, int r, uint32_t col, int a)
{
    x /= VIZ_FX; y /= VIZ_FX; r /= VIZ_FX;
    if (a < 40 || r < 1 || !inside(x - r, y - r, x + r, y + r)) return;
    disc(nearest_pen(col, a), x, y, r);
}
static void pc_ring(void *c, int x, int y, int r, int t, uint32_t col, int a)
{
    x /= VIZ_FX; y /= VIZ_FX; r /= VIZ_FX; t /= VIZ_FX;
    if (a < 40 || r < 2 || !inside(x - r, y - r, x + r, y + r)) return;
    ring(nearest_pen(col, a), x, y, r, t < 1 ? 1 : t);
}
static void pc_line(void *c, int x0, int y0, int x1, int y1, int t, uint32_t col, int a)
{
    WORD tw = t / VIZ_FX;
    x0 /= VIZ_FX; y0 /= VIZ_FX; x1 /= VIZ_FX; y1 /= VIZ_FX;
    if (a < 40) return;
    if (!inside((x0 < x1 ? x0 : x1) - tw, (y0 < y1 ? y0 : y1) - tw, (x0 > x1 ? x0 : x1) + tw, (y0 > y1 ? y0 : y1) + tw)) return;
    if (tw <= 1) line(nearest_pen(col, a), x0, y0, x1, y1);
    else thick_line(nearest_pen(col, a), x0, y0, x1, y1, tw);
}
static void pc_poly(void *c, const int *p, int n, uint32_t col, int a)
{
    WORD q[2 * 96];
    int i;
    if (a < 40 || n > 96) return;
    for (i = 0; i < n; i++) {
        q[i * 2] = p[i * 2] / VIZ_FX;
        q[i * 2 + 1] = p[i * 2 + 1] / VIZ_FX;
        if (!inside(q[i * 2], q[i * 2 + 1], q[i * 2], q[i * 2 + 1])) return;
    }
    poly(nearest_pen(col, a), q, n);
}
static void pc_text(void *c, int x, int y, const char *s, uint32_t col, int a)
{
    if (!font_small) return;
    SetFont(rp, font_small);
    SetSoftStyle(rp, 0, FSF_BOLD);
    SetDrMd(rp, JAM1);
    SetAPen(rp, nearest_pen(col, 255));
    Move(rp, x / VIZ_FX, y / VIZ_FX + font_small->tf_Baseline / 2);
    Text(rp, (STRPTR)s, strlen(s));
}

static struct VizColours viz_colours(void)
{
    struct VizColours vc;
    vc.grad = themes[app.theme].grad;
    vc.cap = ((uint32_t)themes[app.theme].peak[0] << 16) | ((uint32_t)themes[app.theme].peak[1] << 8) | themes[app.theme].peak[2];
    return vc;
}

static void draw_viz_pens(void)
{
    struct VizCanvas cv;
    struct VizColours vc = viz_colours();
    cv.ctx = NULL; cv.rect = pc_rect; cv.rrect = pc_rrect; cv.disc = pc_disc; cv.ring = pc_ring;
    cv.line = pc_line; cv.poly = pc_poly; cv.text = pc_text;
    viz_draw(&viz, &cv, BB_STYLE(app.mode), lay.vx, lay.vy, lay.vw, lay.vh, &vc, vis_window);
}

/* ---- progress bar ---- */

/* 0..1000, -1 nothing to show, -2 a live stream */
static int progress_pos(void)
{
    if (disp_state != PS_PLAYING && disp_state != PS_PAUSED) return -1;
    if (disp_stream) return -2;
    if (seeking || seek_show > 0) return seek_pm;
    if (!disp_duration) return -1;
    if (disp_elapsed >= disp_duration) return 1000;
    return (int)(disp_elapsed * 1000 / disp_duration);
}

static void draw_progress(void)
{
    int pos = progress_pos();
    WORD y = lay.pb_y, t = lay.pb_t;
    if (pos == -1) return;
    box(pen_black, lay.pb_x0, y - t / 2 + 1, lay.pb_x1, y + t / 2 + 1);
    box(pos == -2 ? pen_bg[BG_PENS / 2] : pen_frame, lay.pb_x0, y - t / 2, lay.pb_x1, y + t / 2);
    if (pos >= 0) {
        WORD xp = lay.pb_x0 + (LONG)(lay.pb_x1 - lay.pb_x0) * pos / 1000, k;
        for (k = 0; k < 8; k++) {
            WORD a = lay.pb_x0 + (xp - lay.pb_x0) * k / 8, e = lay.pb_x0 + (xp - lay.pb_x0) * (k + 1) / 8;
            box(pen_grad[GRAD_PENS - 1 - k * (GRAD_PENS - 1) / 7], a, y - t / 2, e, y + t / 2);
        }
        if (inside(xp - t * 2, y - t * 2, xp + t * 2, y + t * 2)) {
            disc(pen_white, xp, y, t * 19 / 10 / 2 + t / 2);
            disc(pen_grad[GRAD_PENS / 2], xp, y, t / 2);
        }
    }
}

static void draw_volume_pens(void)
{
    WORD y = lay.pb_y, t = lay.pb_t, r = lay.vol_r, ix = lay.vol_icon_x, k;
    WORD xp = lay.vol_x0 + (LONG)(lay.vol_x1 - lay.vol_x0) * app.volume / 64;
    WORD cone[8];
    LONG pen = app.volume ? pen_white : pen_frame;
    box(pen, ix - r, y - r * 4 / 10, ix - r * 4 / 10, y + r * 4 / 10);
    cone[0] = ix - r * 5 / 10; cone[1] = y - r * 4 / 10;
    cone[2] = ix + r * 2 / 10; cone[3] = y - r;
    cone[4] = ix + r * 2 / 10; cone[5] = y + r;
    cone[6] = ix - r * 5 / 10; cone[7] = y + r * 4 / 10;
    poly(pen, cone, 4);
    for (k = 0; k < 3; k++) {
        WORD bx = ix + r * (45 + k * 30) / 100, bh = r * (3 + k * 3) / 10;
        box(app.volume > k * 21 ? pen_white : pen_frame, bx, y - bh, bx + r / 6, y + bh);
    }
    box(pen_black, lay.vol_x0, y - t / 2 + 1, lay.vol_x1, y + t / 2 + 1);
    box(pen_frame, lay.vol_x0, y - t / 2, lay.vol_x1, y + t / 2);
    if (xp > lay.vol_x0) box(pen_grad[GRAD_PENS / 2], lay.vol_x0, y - t / 2, xp, y + t / 2);
    if (inside(xp - t * 2, y - t * 2, xp + t * 2, y + t * 2)) disc(pen_white, xp, y, t * 17 / 10 / 2 + t / 2);
}

/* 1: on the slider, 2: on the speaker (mute) */
static int volume_hit(WORD x, WORD y)
{
    WORD band = lay.h / 22;
    if (y < lay.pb_y - band || y > lay.pb_y + band) return 0;
    if (x >= lay.vol_x0 - lay.pb_t * 2 && x <= lay.vol_x1 + lay.pb_t * 2) return 1;
    if (x >= lay.vol_icon_x - lay.vol_r - 2 && x <= lay.vol_icon_x + lay.vol_r + 2) return 2;
    return 0;
}

static int volume_at(WORD x)
{
    LONG v = (LONG)(x - lay.vol_x0) * 64 / (lay.vol_x1 - lay.vol_x0 ? lay.vol_x1 - lay.vol_x0 : 1);
    return v < 0 ? 0 : v > 64 ? 64 : (int)v;
}

static int progress_hit(WORD x, WORD y)
{
    if (!disp_seekable || disp_stream || (disp_state != PS_PLAYING && disp_state != PS_PAUSED)) return 0;
    return x >= lay.pb_x0 - lay.pb_t * 2 && x <= lay.pb_x1 + lay.pb_t * 2 &&
           y >= lay.pb_y - lay.h / 22 && y <= lay.pb_y + lay.h / 30;
}

static int progress_at(WORD x)
{
    LONG pm = (LONG)(x - lay.pb_x0) * 1000 / (lay.pb_x1 - lay.pb_x0 ? lay.pb_x1 - lay.pb_x0 : 1);
    return pm < 0 ? 0 : pm > 1000 ? 1000 : (int)pm;
}

static void draw_transport(void)
{
    int i;
    for (i = B_PREV; i <= B_NEXT; i++) {
        struct Btn *b = &lay.btn[i];
        WORD s = b->r / 2, t = b->r / 12 + 1;
        WORD cx = b->cx, cy = b->cy;
        LONG pen = (pressed == i && hover_press == i) ? pen_dim : pen_white;
        ring(pressed == i && hover_press == i ? pen_white : pen_ring, cx, cy, b->r, b->r > 30 ? 2 : 1);

        {
            /* Battery Buddy media card icons: u = 0.17 of the diameter */
            WORD u = b->r * 34 / 100, tri[6], k, pass;
            BOOL show_pause = (disp_state == PS_PLAYING || disp_state == PS_CONNECTING ||
                               disp_state == PS_BUFFERING);
            BOOL show_stop = show_pause && disp_stream && disp_state == PS_PLAYING;
            (void)s; (void)t;
            for (pass = 0; pass < 2; pass++) {
                WORD o = pass ? 0 : 2;
                LONG pn = pass ? pen : pen_black;
                if (i == B_PREV || i == B_NEXT) {
                    WORD sg = i == B_NEXT ? 1 : -1;
                    tri[0] = cx + sg * u + o;            tri[1] = cy + o;
                    tri[2] = cx - sg * u * 6 / 10 + o;   tri[3] = cy - u * 125 / 100 + o;
                    tri[4] = cx - sg * u * 6 / 10 + o;   tri[5] = cy + u * 125 / 100 + o;
                    poly(pn, tri, 3);
                    k = cx + sg * u * 11 / 10;
                    box(pn, k - u / 5 + o, cy - u * 125 / 100 + o, k + u / 5 + o, cy + u * 125 / 100 + o);
                } else if (show_stop) {
                    box(pn, cx - u + o, cy - u + o, cx + u + o, cy + u + o);
                } else if (show_pause) {
                    box(pn, cx - u + o, cy - u * 13 / 10 + o, cx - u / 4 + o, cy + u * 13 / 10 + o);
                    box(pn, cx + u / 4 + o, cy - u * 13 / 10 + o, cx + u + o, cy + u * 13 / 10 + o);
                } else {
                    tri[0] = cx - u * 8 / 10 + o;  tri[1] = cy - u * 14 / 10 + o;
                    tri[2] = cx + u * 13 / 10 + o; tri[3] = cy + o;
                    tri[4] = cx - u * 8 / 10 + o;  tri[5] = cy + u * 14 / 10 + o;
                    poly(pn, tri, 3);
                }
            }
        }
    }
}

/* shuffle and repeat, drawn with pens (the classic picture) */
static void draw_shufrep(void)
{
    int i, k;
    for (i = B_SHUF; i <= B_REP; i++) {
        struct Btn *b = &lay.btn[i];
        WORD bs = b->r * 25 / 10, cx = b->cx, cy = b->cy, t = bs * 6 / 100 < 1 ? 1 : bs * 6 / 100, a = bs * 9 / 100 + 1, p[8];
        LONG pen = (i == B_SHUF ? app.shuffle : app.repeat) ? pen_white : pen_ring;
        if (b->r <= 0) continue;
        if (pressed == i && hover_press == i) disc(pen_dim, cx, cy, b->r);
        if (i == B_REP) {
            box(pen, cx - bs * 30 / 100, cy - bs * 14 / 100, cx - bs * 30 / 100 + t, cy + bs * 4 / 100);
            box(pen, cx - bs * 30 / 100, cy - bs * 14 / 100, cx + bs * 18 / 100, cy - bs * 14 / 100 + t);
            p[0] = cx + bs * 16 / 100; p[1] = cy - bs * 14 / 100 + t / 2 - a;
            p[2] = cx + bs * 30 / 100; p[3] = cy - bs * 14 / 100 + t / 2;
            p[4] = cx + bs * 16 / 100; p[5] = cy - bs * 14 / 100 + t / 2 + a;
            poly(pen, p, 3);
            box(pen, cx + bs * 30 / 100 - t, cy - bs * 4 / 100, cx + bs * 30 / 100, cy + bs * 14 / 100);
            box(pen, cx - bs * 18 / 100, cy + bs * 14 / 100 - t, cx + bs * 30 / 100, cy + bs * 14 / 100);
            p[0] = cx - bs * 16 / 100; p[1] = cy + bs * 14 / 100 - t / 2 - a;
            p[2] = cx - bs * 30 / 100; p[3] = cy + bs * 14 / 100 - t / 2;
            p[4] = cx - bs * 16 / 100; p[5] = cy + bs * 14 / 100 - t / 2 + a;
            poly(pen, p, 3);
        } else {
            for (k = -1; k <= 1; k += 2) {
                WORD ya = cy + k * bs * 14 / 100, yb = cy - k * bs * 14 / 100;
                WORD xa = cx - bs * 30 / 100, xb = cx + bs * 16 / 100;
                p[0] = xa; p[1] = ya - t / 2;
                p[2] = xb; p[3] = yb - t / 2;
                p[4] = xb; p[5] = yb + t / 2 + 1;
                p[6] = xa; p[7] = ya + t / 2 + 1;
                poly(pen, p, 4);
                p[0] = xb - 1; p[1] = yb - a;
                p[2] = cx + bs * 30 / 100; p[3] = yb;
                p[4] = xb - 1; p[5] = yb + a;
                poly(pen, p, 3);
            }
        }
    }
}

/* 0 bars, 1 mirror, 2 wave: the little picture on the mode button */
static int mode_icon(void)
{
    if (app.mode == MODE_MIRROR || app.mode == MODE_BB + 1) return 1;
    if (app.mode == MODE_SCOPE || app.mode == MODE_BB + 5) return 2;
    return 0;
}

static BOOL current_is_fav(void)
{
    struct PlItem *it = pl_get(&app.pl, app.cur);
    return it && pl_find(&app.favs, it->location) != NULL;
}

static void draw_side(void)
{
    /* Battery Buddy's media card icons, without circles (as in hqrender.c) */
    static const WORD ca[10] = {0, 588, 951, 951, 588, 0, -588, -951, -951, -588};
    static const WORD sa[10] = {-1000, -809, -309, 309, 809, 1000, 809, 309, -309, -809};
    struct Btn *b;
    WORD pts[20], bs;
    int i;

    for (i = B_STAR; i <= B_LIST; i++)
        if (pressed == i && hover_press == i) disc(pen_dim, lay.btn[i].cx, lay.btn[i].cy, lay.btn[i].r);

    /* star: favourite (yellow when it is one) */
    b = &lay.btn[B_STAR];
    bs = b->r * 25 / 10;
    for (i = 0; i < 10; i++) {
        WORD rr = (i % 2 == 0) ? bs * 31 / 100 : bs * 13 / 100;
        pts[i * 2] = b->cx + ca[i] * rr / 1000;
        pts[i * 2 + 1] = b->cy + bs / 50 + sa[i] * rr / 1000;
    }
    poly(current_is_fav() ? pen_star : pen_white, pts, 10);

    /* bars: visualiser mode */
    b = &lay.btn[B_MODE];
    bs = b->r * 25 / 10;
    {
        static const UBYTE hs[3] = {34, 50, 26};
        WORD bw = bs * 12 / 100 < 2 ? 2 : bs * 12 / 100, step = bw * 21 / 10;
        WORD bx = b->cx - (step * 2 + bw) / 2, bb = b->cy + bs * 20 / 100;
        for (i = 0; i < 3; i++) {
            WORD x = bx + i * step, hh = bs * hs[i] / 100;
            if (mode_icon() == 1)
                box(pen_white, x, b->cy - hh / 2, x + bw - 1, b->cy + hh / 2);
            else if (mode_icon() == 2)
                box(pen_white, x, i == 1 ? b->cy : b->cy - hh / 2, x + bw - 1, i == 1 ? b->cy + hh / 2 : b->cy);
            else
                box(pen_white, x, bb - hh, x + bw - 1, bb);
        }
    }

    /* dots: colour theme */
    b = &lay.btn[B_THEME];
    bs = b->r * 25 / 10;
    {
        WORD dr = bs / 10 < 1 ? 1 : bs / 10;
        disc(pen_grad[GRAD_PENS - 1], b->cx - dr * 25 / 10, b->cy, dr);
        disc(pen_grad[GRAD_PENS / 2], b->cx, b->cy, dr);
        disc(pen_grad[0], b->cx + dr * 25 / 10, b->cy, dr);
    }

    /* note: playlist */
    b = &lay.btn[B_LIST];
    bs = b->r * 25 / 10;
    {
        WORD nx = b->cx, ny = b->cy, flag[8];
        disc(pen_white, nx - bs * 12 / 100, ny + bs * 14 / 100, bs * 9 / 100 + 1);
        box(pen_white, nx - bs * 6 / 100, ny - bs * 24 / 100, nx - bs * 2 / 100, ny + bs * 14 / 100);
        flag[0] = nx - bs * 2 / 100; flag[1] = ny - bs * 24 / 100;
        flag[2] = nx + bs * 20 / 100; flag[3] = ny - bs * 10 / 100;
        flag[4] = nx + bs * 20 / 100; flag[5] = ny - bs * 2 / 100;
        flag[6] = nx - bs * 2 / 100; flag[7] = ny - bs * 14 / 100;
        poly(pen_white, flag, 4);
    }

    if (app.winstyle != WS_BORDERLESS) return;

    /* close */
    b = &lay.btn[B_CLOSE];
    {   /* an AmigaOS-style close gadget: a box with a small square inside */
        WORD s = b->r * 62 / 100, t = b->r / 9 + 1, q = s * 38 / 100;
        LONG pen = (pressed == B_CLOSE && hover_press == B_CLOSE) ? pen_white : pen_ring;
        box(pen, b->cx - s, b->cy - s, b->cx + s, b->cy - s + t - 1);
        box(pen, b->cx - s, b->cy + s - t + 1, b->cx + s, b->cy + s);
        box(pen, b->cx - s, b->cy - s, b->cx - s + t - 1, b->cy + s);
        box(pen, b->cx + s - t + 1, b->cy - s, b->cx + s, b->cy + s);
        box(pen_white, b->cx - q, b->cy - q, b->cx + q, b->cy + q);
    }

    /* resize grip (15% smaller than it was) */
    {
        WORD x1 = lay.w - lay.h / 16, y1 = lay.h - lay.h / 16, g = lay.h * 85 / 1400;
        for (i = 1; i <= 3; i++)
            thick_line(pen_ring, x1 - g * i / 2 * 1, y1, x1, y1 - g * i / 2 * 1, 2);
    }
}

static void format_time(char *buf, ULONG secs)
{
    sprintf(buf, "%lu:%02lu", (unsigned long)(secs / 60), (unsigned long)(secs % 60));
}

/* the three lines of text, for both renderers */
/* the decoder and DSP figures: under the four buttons at the top right in
   the smooth picture (one per line), else on the status line */
static ULONG clock_now(void);
static char perf[120];
static int fig_every = 1;       /* menu: the figures under the buttons every n seconds, 0 off */
static const int fig_choices[] = { 0, 1, 2, 3, 4, 5, 10 };
static char perf_top[40];       /* the first line: fps, and the DSP visualiser's rate */
static char q_mhi[48];

static void perf_add(const char *s)
{
    if (perf[0]) strcat(perf, "\n");
    strncat(perf, s, sizeof(perf) - strlen(perf) - 1);
}

/* hq: for the smooth picture, which shows the volume under its slider and
   "Paused" over the visualiser itself */
static void build_texts(const char **title, const char **artist, char *status, int hq)
{
    perf[0] = 0;
    perf_top[0] = 0;
    if (disp_state == PS_PLAYING) disp_elapsed = clock_now() / 1000;
    *title = disp_title[0] ? disp_title : "AmiWave";
    *artist = disp_artist;
    /* the smooth picture draws Cyrillic with its own fonts */
    if (hq == 2) {
        if (disp_title[0] && disp_title_w[0]) *title = disp_title_w;
        if (disp_artist_w[0]) *artist = disp_artist_w;
    }
    if (disp_state == PS_ERROR || disp_msg[0]) *artist = disp_msg;
    else if (!disp_title[0] && !disp_artist[0]) *artist = "Press the note for your playlist";

    status[0] = 0;
    if (disp_state == PS_PLAYING || disp_state == PS_PAUSED) {
        char t[16];
        format_time(t, disp_elapsed);
        /* the frame rate first, then the song's time */
        /* with the timings on, tighter spacing so it all fits on one line */
        sprintf(status, app.timings ? "%lu fps  " : "%lu fps   ", (unsigned long)t_fps);
        if (disp_stream) sprintf(status + strlen(status), "LIVE  %s", t);
        else if (disp_duration) {
            char d[16];
            ULONG el = (seeking || seek_show > 0) ? disp_duration * seek_pm / 1000 : disp_elapsed;
            format_time(t, el);
            format_time(d, disp_duration);
            sprintf(status + strlen(status), "%s / %s", t, d);
        } else strcat(status, t);
        if (app.timings) {
            char a[12], b[12], c[12];
            fmt_ms(a, t_draw_us); fmt_ms(b, t_copy_us); fmt_ms(c, t_fft_us);
            /* times in ms; the last figure is the 68k's time on the window */
            sprintf(status + strlen(status), "  %s %s  copy%s %s  fft %s  %lu%%",
                    (arm_gfx && app.armgfx && arm_scr_ok && hq_active) ? "ARM wait" :
                    (ppc_gfx && app.ppcgfx && hq_active) ? "PPC wait" : "draw",
                    a, copy_path, b, c, (unsigned long)t_load);
            /* the decoder is named under the buttons; only the DSP one here */
            if (strcmp(disp_decoder, "DSP decoding") == 0) strcat(status, "  DSP decoding");

        } else {
        if (disp_bitrate) sprintf(status + strlen(status), "   %lu kbps", (unsigned long)disp_bitrate);
        if (disp_rate) sprintf(status + strlen(status), "   %lu.%lu kHz",
                               (unsigned long)(disp_rate / 1000), (unsigned long)(disp_rate % 1000 / 100));
        if (disp_decoder[0]) {
            strcat(status, "   ");
            strcat(status, disp_decoder);
#ifndef AW_NO_PPC
            if (app.decoder == DEC_PPC && strcmp(disp_decoder, "PPC")) strcat(status, " (no PPC)");
#endif
            if (app.ps.paula_hz)
                sprintf(status + strlen(status), ", Paula %lu kHz", (unsigned long)((app.ps.paula_hz + 500) / 1000));
            else if (app.ps.paula && app.ps.paula_note[0] && strncmp(disp_decoder, "MHI", 3) && strcmp(disp_decoder, "DSP decoding")) {
                strcat(status, " - ");
                strcat(status, app.ps.paula_note);
            }
            /* the MHI driver chosen but not playing: say why, for as long as it lasts */
            if ((app.decoder == DEC_ZZ9K || (app.decoder == DEC_AUTO && !strncmp(disp_mhi_note, "ZZ9000: ", 8))) &&
                strncmp(disp_decoder, "ZZ9000", 6) && disp_mhi_note[0]) {
                strcat(status, " - ");
                strncat(status, disp_mhi_note, 60);
            }
            if (app.decoder == DEC_MHI && strncmp(disp_decoder, "MHI", 3) && strcmp(disp_decoder, "DSP decoding")) {
                strcat(status, " - ");
                strncat(status, disp_mhi_note[0] ? disp_mhi_note : "MHI not used", 60);
            }
        }
        }
        if (disp_state == PS_PAUSED && !hq) strcat(status, "   PAUSED");
    }
    /* the figures under the buttons, whatever Show timings says. The PPC
       drawing share and the buffer are read once a second: each change
       redraws the figures and sends them to the screen */
    static ULONG fig_ms;
    static int fig_dp = -1;
    static ULONG fig_kb;
    if (fig_dp < 0 || (ULONG)(gui_ms() - fig_ms) >= 1000) {
        fig_ms = gui_ms();
        fig_dp = ppc_gfx ? ppcgfx_busy_pm(ppc_gfx) : 0;
        fig_kb = app.ps.net_kb;
    }
    if (disp_state == PS_PLAYING || disp_state == PS_PAUSED) {
        /* gaps and skipped frames first: only four lines fit there */
        if (app.ps.mp3_err) {
            char q[40];
            sprintf(q, "MP3 errors %lu", (unsigned long)app.ps.mp3_err);
            perf_add(q);
        }
        if (app.ps.ahi_dry) {
            char q[40];
            sprintf(q, "Sound gaps %lu", (unsigned long)app.ps.ahi_dry);
            perf_add(q);
        }
        if (app.ps.ahi_restarts) {
            char q[40];
            sprintf(q, "AHI restarts %lu", (unsigned long)app.ps.ahi_restarts);
            perf_add(q);
        }
        {
            char q[40];
            if (strcmp(disp_decoder, AW_CPU) == 0 && strcmp(AW_CPU, "PPC") && app.ps.synth_pct + app.ps.dec_pct) {
                sprintf(q, "68k decode %d%%", app.ps.dec_pct); perf_add(q);
                sprintf(q, "68k synth %d%%", app.ps.synth_pct); perf_add(q);
            }
            if (strcmp(disp_decoder, "mpega") == 0 && app.ps.dec_pct) {
                sprintf(q, "mpega decode %d%%", app.ps.dec_pct); perf_add(q);
            }
            if (strcmp(disp_decoder, "PPC") == 0) {
                /* the PowerPC's share, to a tenth: on OS4 and MorphOS it is
                   often under 1% */
                sprintf(q, "PPC decode %d.%d%%", app.ps.dec_pm / 10, app.ps.dec_pm % 10); perf_add(q);
            }
            /* drawing on the PowerPC too (WarpOS): its own share */
            if (ppc_gfx && app.ppcgfx && hq_active) {
                sprintf(q, "PPC draw %d.%d%%", fig_dp / 10, fig_dp % 10);
                perf_add(q);
            }
            if (strncmp(disp_decoder, "68k+DSP", 7) == 0 && app.ps.dec_pct) {
                sprintf(q, "68k decode %d%%", app.ps.dec_pct); perf_add(q);
                if (dsp_busy_pct >= 0) { sprintf(q, app.ps.dsp_imdct ? "DSP decode %d%%" : "DSP synth %d%%", dsp_busy_pct); perf_add(q); }
            }
        }
        if ((strncmp(disp_decoder, "MHI", 3) == 0 && app.ps.mhi_driver[0]) ||
            strcmp(disp_decoder, "DSP decoding") == 0) {
            /* which driver is decoding: "DSP3210mpeg" for mhimdev (the DSP
               decodes), "MHI z3660" for mhiz3660.library (no "mhi" twice,
               no ".library") */
            if (disp_decoder[0] == 'D')
                aw_strlcpy(q_mhi, "DSP3210mpeg", sizeof(q_mhi));
            else {
                const char *f = FilePart((STRPTR)app.ps.mhi_driver);
                char nm[41], *e;
                if ((f[0] | 32) == 'm' && (f[1] | 32) == 'h' && (f[2] | 32) == 'i' && f[3] && f[3] != '.') f += 3;
                aw_strlcpy(nm, f, sizeof(nm));
                e = strstr(nm, ".library");
                if (e) *e = 0;
                sprintf(q_mhi, "MHI %s", nm);
            }
            perf_add(q_mhi);
            if (app.ps.dec_pct) {
                char q[40];
                sprintf(q, "68k spectrum %d%%", app.ps.dec_pct);
                perf_add(q);
            }
            if (app.timings) {
                /* with Show timings: what the driver holds and has given back */
                char q[40];
                sprintf(q, "Holds %u back %lu", (unsigned)app.ps.mhi_held, (unsigned long)app.ps.mhi_back);
                perf_add(q);
                if (p2a_active()) {
                    static char q2[64];
                    p2a_stats(q2);
                    perf_add(q2);
                }
            }
            if (app.ps.mhi_dry) {
                char q[40];
                sprintf(q, "MHI ran dry %lu", (unsigned long)app.ps.mhi_dry);
                perf_add(q);
            }
        }
        /* radio: how much is waiting */
        if (disp_stream) {
            char q[40];
            sprintf(q, "Stream buffer %lu KB", (unsigned long)fig_kb);
            perf_add(q);
        }

    }
    {   /* the figures held for the chosen time: each change is redrawn and
           sent to the screen. Shown at once when lines come or go. */
        static char held[sizeof(perf)];
        static ULONG held_ms;
        static int have;
        int nn = 0, nh = 0;
        const char *c;
        for (c = perf; *c; c++) nn += *c == '\n';
        for (c = held; *c; c++) nh += *c == '\n';
        if (!fig_every) perf[0] = 0;
        else if (!have || nn != nh || !perf[0] != !held[0] ||
                 (ULONG)(gui_ms() - held_ms) >= (ULONG)fig_every * 1000) {
            aw_strlcpy(held, perf, sizeof(held));
            held_ms = gui_ms();
            have = 1;
        } else
            aw_strlcpy(perf, held, sizeof(perf));
    }
    if (decoder_note > 0) {
        /* one name per DEC_ value (shared.h): the compiler checks the count */
        static const char *names[NDECODERS] = { "Decoder: Auto", "Decoder: 68k", "Decoder: PowerPC", "Decoder: MHI ",
                                                "Decoder: ZZ9000 card", "Decoder: 68k + DSP3210", "Decoder: mpega.library" };
        typedef char names_complete[(sizeof(names) / sizeof(names[0]) == 7 && NDECODERS == 7) ? 1 : -1];
        (void)sizeof(names_complete);
        if (status[0]) strcat(status, "   ");
        if (dsp_note[0]) strncat(status, dsp_note, 60);
        else if (app.decoder >= 0 && app.decoder < NDECODERS && names[app.decoder]) {
            strcat(status, names[app.decoder]);
            if (app.decoder == DEC_MHI) {
                const char *f = FilePart((STRPTR)app.ps.mhi_driver);
                strncat(status, f, 60);
            }
        }
    } else
        dsp_note[0] = 0;
    if (dspvis_active() && (disp_state == PS_PLAYING || disp_state == PS_PAUSED)) {
        ULONG secs, micros;
        CurrentTime(&secs, &micros);
        if (secs != dsp_second) {          /* answers in the last second */
            dsp_rate = dsp_second ? dsp_results : 0;
            dsp_results = 0;
            dsp_second = secs;
        }
        sprintf(perf_top + strlen(perf_top), "%sDSP %d/s", perf_top[0] ? "   " : "",
                disp_state == PS_PLAYING ? dsp_rate : 0);
    }
    if (perf_top[0]) {      /* fps (and the DSP rate) on the first line */
        char rest[sizeof(perf)];
        aw_strlcpy(rest, perf, sizeof(rest));
        aw_strlcpy(perf, perf_top, sizeof(perf));
        if (rest[0]) { strcat(perf, "\n"); strncat(perf, rest, sizeof(perf) - strlen(perf) - 1); }
    }
    if (app.volume < 64 && !hq) sprintf(status + strlen(status), "   volume %d%%", app.volume * 100 / 64);
}

static WORD text_maxw(WORD x)
{
    return lay.btn[B_STAR].cx - lay.btn[B_STAR].r - x - lay.h / 20;
}

/* where the status text goes on to a second line, or 0: at the last
   "   " between two parts that fits, else at the last space */
static LONG status_cut(const char *s)
{
    struct TextExtent te;
    LONG len = strlen(s), fit, i;
    SetFont(rp, font_small);
    SetSoftStyle(rp, 0, FSF_BOLD);
    fit = TextFit(rp, (STRPTR)s, len, &te, NULL, 1, lay.status_w, 32767);
    if (fit >= len) return 0;
    for (i = fit; i > 0; i--) if (s[i] == ' ' && s[i - 1] == ' ') { while (i > 0 && s[i - 1] == ' ') i--; return i; }
    for (i = fit; i > 0; i--) if (s[i] == ' ') return i;
    return fit;
}

static void draw_text(void)
{
    WORD x = lay.text_x, maxw = text_maxw(x);
    WORD y = lay.title_y;
    char status[320];
    const char *title, *artist;

    build_texts(&title, &artist, status, 0);
    if (perf[0]) {          /* no room under the buttons here: on the status line */
        const char *p = perf;
        char *o = status + strlen(status);
        *o++ = ' '; *o++ = ' '; *o++ = ' ';
        for (; *p && o < status + 300; p++) {
            if (*p == '\n') { *o++ = ','; *o++ = ' '; }
            else *o++ = *p;
        }
        *o = 0;
    }
    text_shadow(font_title, title, x, y, maxw, pen_white);
    if (font_title) y += font_title->tf_YSize + lay.h / 60;
    text_shadow(font_artist, artist, x, y, maxw, disp_state == PS_ERROR ? pen_star : pen_white);
    if (font_small && status[0]) {
        LONG cut = status_cut(status);
        WORD lh = font_small->tf_YSize + 1;
        box(pen_dim, lay.status_x, lay.line_y, lay.status_x + lay.status_w, lay.line_y);
        if (cut > 0) {
            char first[200];
            memcpy(first, status, cut);
            first[cut] = 0;
            text_shadow(font_small, first, lay.status_x, lay.status_y, lay.status_w, pen_white);
            while (status[cut] == ' ') cut++;
            text_shadow(font_small, status + cut, lay.status_x, lay.status_y + lh, lay.status_w, pen_white);
        } else
            text_shadow(font_small, status, lay.status_x, lay.status_y, lay.status_w, pen_white);
    } else if (font_small)
        box(pen_dim, lay.status_x, lay.line_y, lay.status_x + lay.status_w, lay.line_y);
}

/* ---- RTG ------------------------------------------------------------ */

#ifdef __mc68000__
/* classic 68k: the two calls we need, without the CyberGraphX SDK */
#define CYBRMATTR_DEPTH       0x80000007UL
#define CYBRMATTR_ISCYBERGFX  0x80000008UL
#define RECTFMT_ARGB          2

static ULONG GetCyberMapAttr(struct BitMap *bm, ULONG attr)
{
    register ULONG d0 __asm("d0") = attr;
    register struct BitMap *a0 __asm("a0") = bm;
    register struct Library *a6 __asm("a6") = CyberGfxBase;
    __asm volatile ("jsr a6@(-96:W)"
                    : "+r"(d0), "+r"(a0)
                    : "r"(a6)
                    : "d1", "a1", "cc", "memory");
    return d0;
}

static ULONG WritePixelArray(APTR src, UWORD sx, UWORD sy, UWORD mod, struct RastPort *drp,
                             UWORD dx, UWORD dy, UWORD w, UWORD h, UBYTE fmt)
{
    register ULONG d0 __asm("d0") = sx;
    register ULONG d1 __asm("d1") = sy;
    register ULONG d2 __asm("d2") = mod;
    register ULONG d3 __asm("d3") = dx;
    register ULONG d4 __asm("d4") = dy;
    register ULONG d5 __asm("d5") = w;
    register ULONG d6 __asm("d6") = h;
    register ULONG d7 __asm("d7") = fmt;
    register APTR a0 __asm("a0") = src;
    register struct RastPort *a1 __asm("a1") = drp;
    register struct Library *a6 __asm("a6") = CyberGfxBase;
    __asm volatile ("jsr a6@(-126:W)"
                    : "+r"(d0), "+r"(d1), "+r"(a0), "+r"(a1)
                    : "r"(d2), "r"(d3), "r"(d4), "r"(d5), "r"(d6), "r"(d7), "r"(a6)
                    : "cc", "memory");
    return d0;
}

#endif /* __mc68000__ */

/* a true-colour RTG screen? */
static BOOL hq_possible(void)
{
    struct BitMap *bm;
    if (!CyberGfxBase) return FALSE;
    bm = app.win->RPort->BitMap;
    return GetCyberMapAttr(bm, CYBRMATTR_ISCYBERGFX) && GetCyberMapAttr(bm, CYBRMATTR_DEPTH) > 8;
}


/* sends one rectangle of hq_fb to the window */
#if defined(__amigaos4__) && defined(__has_include)
#  if __has_include(<graphics/blitattr.h>)
#    include <graphics/blitattr.h>
#  endif
#endif

static void hq_blit(WORD rx, WORD ry, WORD rw, WORD rh)
{
    if (rw <= 0 || rh <= 0) return;
#if defined(__amigaos4__) && !(defined(BLITA_Source) && defined(BLITT_ARGB32))
#warning "AW: no BltBitMapTags in this SDK: OS4 compositing won't see the picture"
#endif
#if defined(__amigaos4__) && defined(BLITA_Source) && defined(BLITT_ARGB32)
    /* AmigaOS 4: through graphics.library's own blit. With compositing on,
       every window has a bitmap of its own, and cybergraphics'
       WritePixelArray fills it without the compositor noticing: nothing
       showed until the window was resized */
    if (BltBitMapTags(BLITA_Source, (aw_uptr)hq_fb, BLITA_SrcType, BLITT_ARGB32,
                      BLITA_SrcX, rx, BLITA_SrcY, ry, BLITA_SrcBytesPerRow, lay.w * 4,
                      BLITA_Dest, (aw_uptr)app.win->RPort, BLITA_DestType, BLITT_RASTPORT,
                      BLITA_DestX, CX0 + rx, BLITA_DestY, CY0 + ry,
                      BLITA_Width, rw, BLITA_Height, rh, TAG_DONE))
        return;
#endif
    {
#if defined(__BYTE_ORDER__) && __BYTE_ORDER__ == __ORDER_LITTLE_ENDIAN__
#  ifdef RECTFMT_ARGB32
        WritePixelArray(hq_fb, rx, ry, lay.w * 4, app.win->RPort, CX0 + rx, CY0 + ry, rw, rh, RECTFMT_ARGB32);
#  else
        /* the pixels are 0xAARRGGBB values; RECTFMT_ARGB wants A,R,G,B bytes */
        LONG x, y;
        for (y = ry; y < ry + rh; y++)
            for (x = rx; x < rx + rw; x++) hq_fb[y * lay.w + x] = __builtin_bswap32(hq_fb[y * lay.w + x]);
        WritePixelArray(hq_fb, rx, ry, lay.w * 4, app.win->RPort, CX0 + rx, CY0 + ry, rw, rh, RECTFMT_ARGB);
        for (y = ry; y < ry + rh; y++)
            for (x = rx; x < rx + rw; x++) hq_fb[y * lay.w + x] = __builtin_bswap32(hq_fb[y * lay.w + x]);
#  endif
#else
        WritePixelArray(hq_fb, rx, ry, lay.w * 4, app.win->RPort, CX0 + rx, CY0 + ry, rw, rh, RECTFMT_ARGB);
#endif
    }
}

/* ---- straight into the screen ---------------------------------------
   WritePixelArray converts our 32-bit pixels to the screen's format a
   pixel at a time through the RTG system. Here we lock the window's
   layer and the screen bitmap once per frame, convert each changed
   rectangle ourselves for the exact pixel format (15/16/24/32-bit, either
   byte order) and write only the parts of the window that are visible.
   Anything we don't recognise goes the old way. */
#ifdef __mc68000__
#define CYBRMATTR_PIXFMT  0x80000004UL
#define LBMI_PIXFMT       0x84001004UL
#define LBMI_BYTESPERPIX  0x84001005UL
#define LBMI_BYTESPERROW  0x84001006UL
#define LBMI_BASEADDRESS  0x84001007UL

static struct Library *aw_layers;

static APTR LockBitMapTagList(struct BitMap *bm, struct TagItem *tags)
{
    register APTR d0 __asm("d0");
    register struct BitMap *a0 __asm("a0") = bm;
    register struct TagItem *a1 __asm("a1") = tags;
    register struct Library *a6 __asm("a6") = CyberGfxBase;
    __asm volatile ("jsr a6@(-168:W)" : "=r"(d0), "+r"(a0), "+r"(a1) : "r"(a6) : "d1", "cc", "memory");
    return d0;
}
static void UnLockBitMap(APTR h)
{
    register APTR a0 __asm("a0") = h;
    register struct Library *a6 __asm("a6") = CyberGfxBase;
    __asm volatile ("jsr a6@(-174:W)" : "+r"(a0) : "r"(a6) : "d0", "d1", "a1", "cc", "memory");
}
static void aw_LockLayer(struct Layer *l)
{
    register APTR a0 __asm("a0") = 0;
    register struct Layer *a1 __asm("a1") = l;
    register struct Library *a6 __asm("a6") = aw_layers;
    __asm volatile ("jsr a6@(-96:W)" : "+r"(a0), "+r"(a1) : "r"(a6) : "d0", "d1", "cc", "memory");
}
static void aw_UnlockLayer(struct Layer *l)
{
    register struct Layer *a0 __asm("a0") = l;
    register struct Library *a6 __asm("a6") = aw_layers;
    __asm volatile ("jsr a6@(-102:W)" : "+r"(a0) : "r"(a6) : "d0", "d1", "a1", "cc", "memory");
}

typedef void (*conv_fn)(const ULONG *s, UBYTE *d, LONG n);

#define C565(p)  ((((p) >> 8) & 0xF800) | (((p) >> 5) & 0x07E0) | (((p) >> 3) & 0x001F))
#define C565B(p) ((((p) << 8) & 0xF800) | (((p) >> 5) & 0x07E0) | (((p) >> 19) & 0x001F))
#define C555(p)  ((((p) >> 9) & 0x7C00) | (((p) >> 6) & 0x03E0) | (((p) >> 3) & 0x001F))
#define C555B(p) ((((p) << 7) & 0x7C00) | (((p) >> 6) & 0x03E0) | (((p) >> 19) & 0x001F))
#define SW16(v)  ((((v) >> 8) & 0xFF) | (((v) & 0xFF) << 8))

/* 16-bit: two pixels per 32-bit write once the address is aligned */
#define CONV16(name, EXPR)                                                   \
static void name(const ULONG *s, UBYTE *d, LONG n)                           \
{                                                                            \
    UWORD *w = (UWORD *)d;                                                   \
    ULONG *l;                                                                \
    if (n > 0 && ((ULONG)w & 2)) { ULONG p = *s++; *w++ = (UWORD)(EXPR); n--; } \
    l = (ULONG *)w;                                                          \
    while (n >= 2) {                                                         \
        ULONG p = s[0], a = (EXPR) & 0xFFFF, b;                              \
        p = s[1]; b = (EXPR) & 0xFFFF;                                       \
        *l++ = (a << 16) | b;                                                \
        s += 2; n -= 2;                                                      \
    }                                                                        \
    if (n) { ULONG p = *s; *(UWORD *)l = (UWORD)(EXPR); }                    \
}
CONV16(cv_rgb16, C565(p))
CONV16(cv_bgr16, C565B(p))
CONV16(cv_rgb16pc, SW16(C565(p)))
CONV16(cv_bgr16pc, SW16(C565B(p)))
CONV16(cv_rgb15, C555(p))
CONV16(cv_bgr15, C555B(p))
CONV16(cv_rgb15pc, SW16(C555(p)))
CONV16(cv_bgr15pc, SW16(C555B(p)))

static void cv_rgb24(const ULONG *s, UBYTE *d, LONG n)
{ while (n--) { ULONG p = *s++; d[0] = p >> 16; d[1] = p >> 8; d[2] = p; d += 3; } }
static void cv_bgr24(const ULONG *s, UBYTE *d, LONG n)
{ while (n--) { ULONG p = *s++; d[0] = p; d[1] = p >> 8; d[2] = p >> 16; d += 3; } }
static void cv_argb32(const ULONG *s, UBYTE *d, LONG n)
{ CopyMemQuick((APTR)s, d, n * 4); }
static void cv_bgra32(const ULONG *s, UBYTE *d, LONG n)
{ ULONG *l = (ULONG *)d; while (n--) { ULONG p = *s++; *l++ = (p << 24) | ((p & 0xFF00) << 8) | ((p >> 8) & 0xFF00) | 0xFF; } }
static void cv_rgba32(const ULONG *s, UBYTE *d, LONG n)
{ ULONG *l = (ULONG *)d; while (n--) *l++ = (*s++ << 8) | 0xFF; }

static const struct { conv_fn f; UBYTE bpp; const char *name; } conv_tab[14] = {
    { 0, 1, "8-bit" },
    { cv_rgb15, 2, "15-bit RGB" }, { cv_bgr15, 2, "15-bit BGR" },
    { cv_rgb15pc, 2, "15-bit RGB PC" }, { cv_bgr15pc, 2, "15-bit BGR PC" },
    { cv_rgb16, 2, "16-bit RGB" }, { cv_bgr16, 2, "16-bit BGR" },
    { cv_rgb16pc, 2, "16-bit RGB PC" }, { cv_bgr16pc, 2, "16-bit BGR PC" },
    { cv_rgb24, 3, "24-bit RGB" }, { cv_bgr24, 3, "24-bit BGR" },
    { cv_argb32, 4, "32-bit ARGB" }, { cv_bgra32, 4, "32-bit BGRA" }, { cv_rgba32, 4, "32-bit RGBA" }
};

static const char *direct_format(void)
{
    ULONG f;
    if (!CyberGfxBase || !app.win) return NULL;
    f = GetCyberMapAttr(app.win->RPort->BitMap, CYBRMATTR_PIXFMT);
    return f < 14 && conv_tab[f].f ? conv_tab[f].name : NULL;
}

struct HQRect { WORD x, y, w, h; };

/* graphics/clip.h's ClipRect; the field names differ between NDKs, the
   layout doesn't */
struct AWClipRect {
    struct AWClipRect *Next, *prev;
    struct Layer *obscured;         /* lobs: the layer that covers it */
    struct BitMap *BitMap;
    struct Rectangle bounds;
};

static BOOL direct_send(const struct HQRect *r, int n)
{
    struct Window *win = app.win;
    struct Layer *L = win->WLayer;
    ULONG fmt = ~0UL, bpr = 0, bpp = 0, base = 0;
    struct TagItem tags[5];
    struct AWClipRect *cr;
    APTR h;
    int i;
    conv_fn cv;

    if (!aw_layers) aw_layers = OpenLibrary((STRPTR)"layers.library", 39);
    if (!aw_layers || !L) return FALSE;
    tags[0].ti_Tag = LBMI_PIXFMT;      tags[0].ti_Data = (ULONG)&fmt;
    tags[1].ti_Tag = LBMI_BYTESPERROW; tags[1].ti_Data = (ULONG)&bpr;
    tags[2].ti_Tag = LBMI_BYTESPERPIX; tags[2].ti_Data = (ULONG)&bpp;
    tags[3].ti_Tag = LBMI_BASEADDRESS; tags[3].ti_Data = (ULONG)&base;
    tags[4].ti_Tag = TAG_DONE;         tags[4].ti_Data = 0;

    aw_LockLayer(L);
    h = LockBitMapTagList(win->RPort->BitMap, tags);
    if (!h) { aw_UnlockLayer(L); return FALSE; }
    if (fmt >= 14 || !(cv = conv_tab[fmt].f) || bpp != conv_tab[fmt].bpp || !base || bpr < bpp) {
        UnLockBitMap(h);
        aw_UnlockLayer(L);
        return FALSE;
    }
    for (i = 0; i < n; i++) {
        /* the rectangle in screen coordinates (inclusive) */
        LONG ox = L->bounds.MinX + CX0, oy = L->bounds.MinY + CY0;
        LONG ax = ox + r[i].x, ay = oy + r[i].y, bx = ax + r[i].w - 1, by = ay + r[i].h - 1;
        if (r[i].w <= 0 || r[i].h <= 0) continue;
        /* never outside the window's own inner area */
        if (ax < L->bounds.MinX + CX0) ax = L->bounds.MinX + CX0;
        if (ay < L->bounds.MinY + CY0) ay = L->bounds.MinY + CY0;
        if (bx > L->bounds.MaxX - win->BorderRight) bx = L->bounds.MaxX - win->BorderRight;
        if (by > L->bounds.MaxY - win->BorderBottom) by = L->bounds.MaxY - win->BorderBottom;
        for (cr = (struct AWClipRect *)L->ClipRect; cr; cr = cr->Next) {
            LONG x0 = ax, y0 = ay, x1 = bx, y1 = by, y;
            if (cr->obscured) continue;                 /* covered by another window */
            if (x0 < cr->bounds.MinX) x0 = cr->bounds.MinX;
            if (y0 < cr->bounds.MinY) y0 = cr->bounds.MinY;
            if (x1 > cr->bounds.MaxX) x1 = cr->bounds.MaxX;
            if (y1 > cr->bounds.MaxY) y1 = cr->bounds.MaxY;
            if (x1 < x0 || y1 < y0) continue;
            for (y = y0; y <= y1; y++)
                cv(hq_fb + (y - oy) * lay.w + (x0 - ox), (UBYTE *)base + y * bpr + x0 * bpp, x1 - x0 + 1);
        }
    }
    UnLockBitMap(h);
    aw_UnlockLayer(L);
    return TRUE;
}
/* ---- Picasso96 -------------------------------------------------------
   On a Picasso96 screen, cybergraphics.library is P96's emulation, and its
   WritePixelArray converts each 32-bit pixel through generic code. Through
   P96's own p96WritePixelArray AmiWave converts each rectangle itself, into
   the screen's exact format in fast memory, and P96 only copies it. */
#define P96BMA_RGBFORMAT 7
#define P96BMA_ISP96     8

struct AWRenderInfo { APTR Memory; WORD BytesPerRow; WORD pad; ULONG RGBFormat; };

static struct Library *aw_p96;
static int p96_tried;
static UBYTE *p96_buf;
static ULONG p96_bufsize;

static ULONG p96GetBitMapAttr(struct BitMap *bm, ULONG attr)
{
    register ULONG d0 __asm("d0") = attr;
    register struct BitMap *a0 __asm("a0") = bm;
    register struct Library *a6 __asm("a6") = aw_p96;
    __asm volatile ("jsr a6@(-42:W)" : "+r"(d0), "+r"(a0) : "r"(a6) : "d1", "a1", "cc", "memory");
    return d0;
}

static void p96WritePixelArray(struct AWRenderInfo *ri, UWORD sx, UWORD sy, struct RastPort *rp,
                               UWORD dx, UWORD dy, UWORD w, UWORD h)
{
    register struct AWRenderInfo *a0 __asm("a0") = ri;
    register struct RastPort *a1 __asm("a1") = rp;
    register ULONG d0 __asm("d0") = sx;
    register ULONG d1 __asm("d1") = sy;
    register ULONG d2 __asm("d2") = dx;
    register ULONG d3 __asm("d3") = dy;
    register ULONG d4 __asm("d4") = w;
    register ULONG d5 __asm("d5") = h;
    register struct Library *a6 __asm("a6") = aw_p96;
    __asm volatile ("jsr a6@(-102:W)"
                    : "+r"(a0), "+r"(a1), "+r"(d0), "+r"(d1)
                    : "r"(d2), "r"(d3), "r"(d4), "r"(d5), "r"(a6) : "cc", "memory");
}

static BOOL p96_send(const struct HQRect *r, int n)
{
    struct BitMap *bm;
    struct AWRenderInfo ri;
    ULONG f;
    conv_fn cv = NULL;
    int bpp = 4, i;

    if (!p96_tried) { p96_tried = 1; aw_p96 = OpenLibrary((STRPTR)"Picasso96API.library", 2); }
    if (!aw_p96 || !app.win) return FALSE;
    bm = app.win->RPort->BitMap;
    if (!p96GetBitMapAttr(bm, P96BMA_ISP96)) return FALSE;
    f = p96GetBitMapAttr(bm, P96BMA_RGBFORMAT);
    switch (f) {        /* RGBFTYPE: which of our converters makes it */
    case 2:  cv = cv_rgb24;    bpp = 3; break;     /* R8G8B8 */
    case 3:  cv = cv_bgr24;    bpp = 3; break;     /* B8G8R8 */
    case 4:  cv = cv_rgb16pc;  bpp = 2; break;     /* R5G6B5PC */
    case 5:  cv = cv_rgb15pc;  bpp = 2; break;     /* R5G5B5PC */
    case 6:  cv = NULL;        bpp = 4; break;     /* A8R8G8B8: our own pixels */
    case 8:  cv = cv_rgba32;   bpp = 4; break;     /* R8G8B8A8 */
    case 9:  cv = cv_bgra32;   bpp = 4; break;     /* B8G8R8A8 */
    case 10: cv = cv_rgb16;    bpp = 2; break;     /* R5G6B5 */
    case 11: cv = cv_rgb15;    bpp = 2; break;     /* R5G5B5 */
    case 12: cv = cv_bgr16pc;  bpp = 2; break;     /* B5G6R5PC */
    case 13: cv = cv_bgr15pc;  bpp = 2; break;     /* B5G5R5PC */
    default: return FALSE;                         /* 8-bit, A8B8G8R8, YUV: the old way */
    }
    ri.pad = 0;
    for (i = 0; i < n; i++) {
        WORD rx = r[i].x, ry = r[i].y, rw = r[i].w, rh = r[i].h;
        if (rw <= 0 || rh <= 0) continue;
        if (!cv) {
            ri.Memory = hq_fb;
            ri.BytesPerRow = lay.w * 4;
            ri.RGBFormat = 6;
            p96WritePixelArray(&ri, rx, ry, app.win->RPort, CX0 + rx, CY0 + ry, rw, rh);
        } else {
            ULONG bpr = ((ULONG)rw * bpp + 3) & ~3UL, need = bpr * rh;
            LONG y;
            if (need > p96_bufsize) {
                if (p96_buf) FreeVec(p96_buf);
                p96_bufsize = 0;
                p96_buf = AllocVec(need, MEMF_ANY);
                if (!p96_buf) return FALSE;
                p96_bufsize = need;
            }
            for (y = 0; y < rh; y++)
                cv(hq_fb + (ry + y) * lay.w + rx, p96_buf + y * bpr, rw);
            ri.Memory = p96_buf;
            ri.BytesPerRow = (WORD)bpr;
            ri.RGBFormat = f;
            p96WritePixelArray(&ri, 0, 0, app.win->RPort, CX0 + rx, CY0 + ry, rw, rh);
        }
    }
    return TRUE;
}

static void p96_free(void)
{
    if (p96_buf) FreeVec(p96_buf);
    p96_buf = NULL;
    p96_bufsize = 0;
    if (aw_p96) CloseLibrary(aw_p96);
    aw_p96 = NULL;
}
#else
struct HQRect { WORD x, y, w, h; };
static BOOL direct_send(const struct HQRect *r, int n) { (void)r; (void)n; return FALSE; }
static BOOL p96_send(const struct HQRect *r, int n) { (void)r; (void)n; return FALSE; }
static void p96_free(void) { }
static const char *direct_format(void) { return NULL; }
#endif

static void send_rects(struct HQRect *r, int n);

/* sends what a frame changed: the main rectangle, the status band and the
   list of LED cell rectangles */
static void hq_send(const struct HQState *s)
{
    struct HQRect r[HQ_MAX_RECTS + 2];
    int n = 0, i;
    if (s->dirty_w > 0 && s->dirty_h > 0) { r[n].x = s->dirty_x; r[n].y = s->dirty_y; r[n].w = s->dirty_w; r[n].h = s->dirty_h; n++; }
    if (s->dirty2_w > 0 && s->dirty2_h > 0) { r[n].x = s->dirty2_x; r[n].y = s->dirty2_y; r[n].w = s->dirty2_w; r[n].h = s->dirty2_h; n++; }
    for (i = 0; i < s->nrects && i < HQ_MAX_RECTS; i++) {
        r[n].x = s->rects[i].x; r[n].y = s->rects[i].y; r[n].w = s->rects[i].w; r[n].h = s->rects[i].h;
        n++;
    }
    if (n) send_rects(r, n);
}

/* sends rectangles of hq_fb to the window, the fastest way there is */
static void send_rects(struct HQRect *r, int n)
{
    int i;
    if (!n) return;
    if (app.direct && direct_send(r, n)) { copy_path = " direct"; return; }
    /* many small LED cells: one call per cell costs more than sending the
       area around them, once they cover a fair part of it */
    if (n > 12) {
        WORD x0 = 32767, y0 = 32767, x1 = -1, y1 = -1;
        LONG area = 0;
        for (i = 0; i < n; i++) {
            if (r[i].x < x0) x0 = r[i].x;
            if (r[i].y < y0) y0 = r[i].y;
            if (r[i].x + r[i].w > x1) x1 = r[i].x + r[i].w;
            if (r[i].y + r[i].h > y1) y1 = r[i].y + r[i].h;
            area += (LONG)r[i].w * r[i].h;
        }
        if (x1 > x0 && y1 > y0 && area * 4 >= (LONG)(x1 - x0) * (y1 - y0)) {
            r[0].x = x0; r[0].y = y0; r[0].w = x1 - x0; r[0].h = y1 - y0;
            n = 1;
        }
    }
    if (p96_send(r, n)) { copy_path = " P96"; return; }
    copy_path = "";
    for (i = 0; i < n; i++) hq_blit(r[i].x, r[i].y, r[i].w, r[i].h);
}

/* PPC drawing runs one tick ahead: each tick the 68k copies out the frame
   the PPC drew since the last tick and starts the next one, so drawing
   costs the 68k nothing but the copy. */
static WORD ppc_pend_w, ppc_pend_h;

static void ppc_failed(void)
{
    ppcgfx_close(ppc_gfx);
    ppc_gfx = NULL;
    ppc_gfx_failed = TRUE;
    aw_strlcpy(dsp_note, "PPC drawing failed - using the 68k", sizeof(dsp_note));
    decoder_note = 125;
    hq_force_full = 1;
}

static void arm_stop(const char *why)
{
    armgfx_close(arm_gfx);
    arm_gfx = NULL;
    arm_failed = TRUE;
    arm_win = NULL;
    if (why) {
        aw_strlcpy(dsp_note, "ZZ9000 drawing off: ", sizeof(dsp_note));
        strncat(dsp_note, why, sizeof(dsp_note) - 22);
        decoder_note = 125;
    }
    hq_force_full = 1;
}

/* the frame the ARM drew since the last tick: the card copies it in */
static void arm_collect(void)
{
    ULONG t0;
    if (!armgfx_busy(arm_gfx)) return;
    t0 = eclock();
    if (!armgfx_finish(arm_gfx, app.win, CX0, CY0)) { arm_stop("the card stopped answering"); return; }
    if (meter) meter->arm_frames++;
    t_acc_draw += eclock() - t0;
    t_frames++;
}

static void ppc_collect(void)
{
    struct HQState d;
    ULONG t0, t1;
    if (!ppcgfx_busy(ppc_gfx)) return;
    t0 = eclock();
    if (!ppcgfx_finish(ppc_gfx, &d)) { ppc_failed(); return; }
    t1 = eclock();
    t_acc_draw += t1 - t0;          /* only what the 68k had to wait */
    if (!hq_active || ppc_pend_w != lay.w || ppc_pend_h != lay.h) { hq_force_full = 1; return; }
    hq_send(&d);
    t_acc_copy += eclock() - t1;
    t_frames++;
}

static void render_hq(int ahead)
{
    ULONG t0, t1;
    static int lit[VIS_MAX_BARS], pk[VIS_MAX_BARS];
    struct HQState st;
    char status[320];
    const char *title, *artist;
    int i;
    LONG need = (LONG)lay.w * lay.h * 4;

    ppc_collect();                  /* the PPC must be done with hq_fb */
    arm_collect();
    if (need > hq_fb_size) {
        if (hq_fb) FreeVec(hq_fb);
        hq_fb = AllocVec(need, MEMF_ANY);
        hq_fb_size = hq_fb ? need : 0;
        if (!hq_fb) { hq_active = FALSE; return; }
    }
    memset(&st, 0, sizeof(st));
    st.w = lay.w;
    st.h = lay.h;
    st.borderless = app.winstyle == WS_BORDERLESS;
    st.grad = themes[app.theme].grad;
    st.peak = themes[app.theme].peak;
    st.bg = themes[app.theme].bg;
    st.gx0 = lay.gx0; st.gy0 = lay.gy0; st.cols = lay.cols; st.rows = lay.rows;
    st.pitch = lay.pitch; st.cell = lay.cell;
    st.mode = app.mode;
    for (i = 0; i < lay.cols; i++) { lit[i] = vis_bar_rows(&vis, i); pk[i] = vis_peak_row(&vis, i); }
    st.lit = lit; st.peakrow = pk; st.scope = vis_window;
    st.viz = &viz;
    st.viz_style = IS_BB(app.mode) ? BB_STYLE(app.mode) : 0;
    st.vx = lay.vx; st.vy = lay.vy; st.vw = lay.vw; st.vh = lay.vh;
    st.pb_x0 = lay.pb_x0; st.pb_x1 = lay.pb_x1; st.pb_y = lay.pb_y; st.pb_t = lay.pb_t;
    st.pb_pos = progress_pos();
    st.vol_x0 = lay.vol_x0; st.vol_x1 = lay.vol_x1; st.vol_y = lay.pb_y;
    st.vol_icon_x = lay.vol_icon_x; st.vol_r = lay.vol_r; st.vol = app.volume;
    st.vis_off = app.visoff;
    /* only the visualiser changes between frames; the rest is redrawn when it changes */
    st.dyn_x = lay.vx; st.dyn_y = lay.vy; st.dyn_w = lay.vw; st.dyn_h = lay.vh;
    st.force_full = hq_force_full;
    hq_force_full = 0;

    build_texts(&title, &artist, status, 2);
    st.paused = disp_state == PS_PAUSED;
    st.title = title; st.artist = artist; st.status = status;
    /* every 10 seconds, the end of a long title for 4 seconds (the drawing
       only uses it when the title doesn't fit) */
    st.title_alt = title_move && (gui_ms() / 1000) % 10 >= 6;
    /* where the CPU has time for it: the title slides along smoothly */
    st.title_scroll = title_slides();
    st.title_ms = gui_ms();
    st.perf = perf;
    /* under the four buttons, right-aligned with them, above the visualiser */
    st.perf_px = lay.h * 56 / 1000;      /* it may reach down over the visualiser */
    /* right-aligned with the window's right side: under the close gadget's
       box, or the visualiser's right edge in a standard window */
    st.perf_x = app.winstyle == WS_BORDERLESS ? lay.btn[B_CLOSE].cx + lay.btn[B_CLOSE].r * 62 / 100
                                              : lay.vx + lay.vw;
    st.perf_y = lay.btn[B_LIST].cy + lay.btn[B_LIST].r + lay.h * 5 / 1000;
    st.perf_maxw = st.perf_x - (lay.btn[B_STAR].cx - lay.btn[B_STAR].r) + lay.h * 4 / 100;
    st.artist_is_error = disp_state == PS_ERROR;
    st.text_x = lay.text_x;
    st.title_px = lay.title_px;
    st.artist_px = lay.artist_px;
    st.title_y = lay.title_y;
    st.artist_y = lay.artist_y;
    st.status_x = lay.status_x;
    st.status_px = lay.status_px;
    st.status_y = lay.status_y;
    st.status_maxw = lay.status_w;
    st.text_maxw = text_maxw(st.text_x);
    st.artist_maxw = st.text_maxw;
    for (i = 0; i < NBUTTONS && i < HQB_N; i++) {
        st.btn[i].cx = lay.btn[i].cx; st.btn[i].cy = lay.btn[i].cy; st.btn[i].r = lay.btn[i].r;
        st.btn[i].pressed = (pressed == i && hover_press == i);
    }
    if (disp_state == PS_PLAYING && disp_stream) st.play_icon = HQI_STOP;
    else if (disp_state == PS_PLAYING || disp_state == PS_CONNECTING || disp_state == PS_BUFFERING) st.play_icon = HQI_PAUSE;
    else st.play_icon = HQI_PLAY;
    st.fav = current_is_fav();
    st.mode_icon = mode_icon();
    st.shuffle = app.shuffle != 0;
    st.repeat = app.repeat != 0;

    /* the ZZ9000's ARM, when the window is on that card's screen */
    if (app.armgfx && !arm_gfx && !arm_failed) {
        char err[96];
        arm_gfx = armgfx_open(err, sizeof(err));
        arm_win = NULL;
        if (!arm_gfx) {
            arm_failed = TRUE;
            if (strncmp(err, "No aar", 6) != 0 && strncmp(err, "ARM drawing needs", 17) != 0) {
                aw_strlcpy(dsp_note, "ZZ9000 drawing off: ", sizeof(dsp_note));
                strncat(dsp_note, err, sizeof(dsp_note) - 22);
                decoder_note = 125;
            }
        }
    }
    if (arm_gfx && app.armgfx) {
        if (arm_win != app.win) {
            arm_win = app.win;
            arm_scr_ok = armgfx_screen_ok(arm_gfx, app.win);
            st.force_full = 1;
        }
        if (arm_scr_ok) {
            t0 = eclock();
            if (!armgfx_start(arm_gfx, &st)) { arm_stop("the frame didn't fit"); st.force_full = 1; }
            else {
                if (!ahead) arm_collect();          /* clicks: show it now */
                return;
            }
        }
    }

    if (app.ppcgfx && !ppc_gfx && !ppc_gfx_failed) {
        char err[128];
        ppc_gfx = ppcgfx_open((ULONG)app.scr->Width * app.scr->Height, err);
        if (!ppc_gfx) {
            ppc_gfx_failed = TRUE;
            /* no WarpOS at all is normal: draw on the 68k without a word */
            if (strncmp(err, "No WarpOS", 9) != 0 && strncmp(err, "not in", 6) != 0) {
                aw_strlcpy(dsp_note, "PPC drawing off: ", sizeof(dsp_note));
                strncat(dsp_note, err, sizeof(dsp_note) - 19);
                decoder_note = 125;
            }
        }
        st.force_full = 1;
    }
    t0 = eclock();
    if (ppc_gfx && app.ppcgfx && ahead) {
        if (!ppcgfx_start(ppc_gfx, &st, (ULONG *)hq_fb)) ppc_failed();
        ppc_pend_w = lay.w;
        ppc_pend_h = lay.h;
        return;                     /* copied out at the next tick */
    }
    if (ppc_gfx && app.ppcgfx) {
        /* fall back to the 68k for good */
        if (!ppcgfx_render(ppc_gfx, &st, (ULONG *)hq_fb)) { ppc_failed(); return; }
    } else if (!hq_render(&st, hq_fb)) { hq_active = FALSE; return; }
    t1 = eclock();
    t_acc_draw += t1 - t0;
    t_frames++;
    hq_send(&st);
    t_acc_copy += eclock() - t1;
}

static void render_skin(void);

static void render_frame(int ahead)
{
    ULONG t0, t1;
    if (skin_mode && hq_active) {
        render_skin();
        return;
    }
    if (hq_active) {
        render_hq(ahead);
        if (hq_active) return;
    }
    if (!offbm || !pens_ok) return;
    t0 = eclock();
    draw_background();
    if (app.visoff) ;
    else if (IS_BB(app.mode)) draw_viz_pens();
    else draw_leds();
    draw_progress();
    draw_volume_pens();
    draw_text();
    draw_transport();
    draw_shufrep();
    draw_side();
    WaitBlit();
    t1 = eclock();
    BltBitMapRastPort(offbm, 0, 0, app.win->RPort, CX0, CY0, lay.w, lay.h, 0xC0);
    WaitBlit();
    t_acc_draw += t1 - t0;
    t_acc_copy += eclock() - t1;
    t_frames++;
}

/* straight away, for clicks and other changes */
static void render(void) { render_frame(0); }

/* ------------------------------------------------------------------ */
/* visualiser tick                                                      */
/* ------------------------------------------------------------------ */

static void feed_viz(void)
{
    int bands[VIZ_BANDS], peaks[VIZ_BANDS], i;
    viz_ms += 40;
    if (seek_show > 0) seek_show--;
    if (!IS_BB(app.mode) && !(skin_mode && sk_vis >= SKV_STYLE)) return;
    for (i = 0; i < VIZ_BANDS; i++) {
        long l = vis.level[i] * 4096 / (vis.nrows * 256L), p = vis.peak[i] * 4096 / (vis.nrows * 256L);
        bands[i] = l > 4096 ? 4096 : l < 0 ? 0 : (int)l;
        peaks[i] = p > 4096 ? 4096 : p < 0 ? 0 : (int)p;
    }
    viz_step(&viz, viz_ms, disp_state == PS_PLAYING, bands, peaks);
}

static void update_vis_levels(void);

static void update_vis(void)
{
    update_vis_levels();
    feed_viz();
}

/* has the MHI spectrum moved in the last half second? (Layer II files and
   drivers that take everything at once don't give one: then the made-up
   animation stands in) */
static BOOL mhi_spectrum_fresh(void)
{
    static ULONG last_seq, last_tick;
    if (app.ps.mhi_seq != last_seq) { last_seq = app.ps.mhi_seq; last_tick = tick_count; }
    return tick_count - last_tick < 13 && last_seq != 0;
}

static void update_vis_levels(void)
{
    struct PlayerShared *ps = &app.ps;
    int i;

    if (disp_state == PS_PLAYING && (strncmp(disp_decoder, "MHI", 3) == 0 || strcmp(disp_decoder, "DSP decoding") == 0) && mhi_spectrum_fresh()) {
        /* the spectrum read straight from the MP3 data the MHI card plays */
        unsigned char lgb[128];
        ObtainSemaphore(&ps->lock);
        memcpy(lgb, ps->mhi_lg, sizeof(lgb));
        ReleaseSemaphore(&ps->lock);
        vis_update_bins(&vis, lgb);
        for (i = 0; i < VIS_SAMPLES; i++)     /* the scope: a tone at the loudest bin's pitch */
            vis_window[i] = 0;
        {
            int bb = 1, k;
            for (k = 1; k < 100; k++) if (lgb[k] > lgb[bb]) bb = k;
            for (i = 0; i < VIS_SAMPLES; i++)
                vis_window[i] = (WORD)(aw_sin_q15[(i * bb) & 255] * (long)(lgb[bb] > 40 ? lgb[bb] - 40 : 0) / 64);
        }
    } else if (disp_state == PS_PLAYING && (strncmp(disp_decoder, "MHI", 3) == 0 || strcmp(disp_decoder, "DSP decoding") == 0)) {
        /* An MHI decoder plays on its own hardware and gives us no samples:
           make up a lively spectrum instead (the README says so). A smooth
           random shape over the whole width, so every bar moves, with a
           falling slope towards the treble and a kick on the "beat". */
        static ULONG seed = 12345, beat_at;
        static int ctl[10], tgt[10], kick;
        static long lg8[VIS_MAX_BARS];
        int k, nb = vis.nbars;
        seed = seed * 1103515245UL + 12345UL;
        for (k = 0; k < 10; k++) {
            if (((seed >> (k + 8)) & 7) == 0) {
                ULONG r = seed * (k + 3) + (seed >> 13);
                tgt[k] = (int)((r >> 7) % 25) - 12;
            }
            ctl[k] += (tgt[k] - ctl[k]) / 3;
        }
        if (tick_count >= beat_at) { kick = 16; beat_at = tick_count + 10 + ((seed >> 20) & 3); }
        else kick = kick * 3 / 4;
        for (i = 0; i < nb; i++) {
            int x = i * 9 * 256 / (nb > 1 ? nb - 1 : 1);      /* 0..9*256 across the 10 points */
            int c0 = x >> 8, f = x & 255;
            int shape = (ctl[c0] * (256 - f) + ctl[c0 < 9 ? c0 + 1 : 9] * f) >> 8;
            int slope = 74 - i * 34 / (nb ? nb : 1);           /* bass high, treble lower */
            ULONG r = seed ^ (ULONG)(i * 2654435761UL);
            int jitter = (int)((r >> 11) % 7) - 3;
            int beat = kick * (nb - i) / (nb ? nb : 1);
            lg8[i] = slope + shape + jitter + beat;
        }
        for (i = 0; i < VIS_SAMPLES; i++)
            vis_window[i] = (WORD)((aw_sin_q15[(i * 5 + tick_count * 9) & 255] / 5 +
                                    aw_sin_q15[(i * 23 + tick_count * 3) & 255] / 9) * (8 + kick) / 16);
        vis_update_levels(&vis, lg8);
    } else if (disp_state == PS_PLAYING) {
        int idx = ps->vis_idx;
        ULONG frames = ps->vis_frames[idx], off;
        ULONG step = (disp_rate ? disp_rate : 44100) / 25;
        if (ps->vis_seq != last_vis_seq) {
            last_vis_seq = ps->vis_seq;
            ticks_since_vis = 0;
        } else
            ticks_since_vis++;
        if (frames >= VIS_SAMPLES) {
            /* where the music is in that block: by the clock, so it stays in
               step whatever frame rate the window manages */
            eclock();
            if (eclock_freq && TimerBase) {
                ULONG el = eclock() - ps->vis_t0;
                off = (ULONG)((unsigned long long)el * (disp_rate ? disp_rate : 44100) / eclock_freq);
            } else
                off = ticks_since_vis * step;
            if (off > frames - VIS_SAMPLES) off = frames - VIS_SAMPLES;
            for (i = 0; i < VIS_SAMPLES; i++) vis_window[i] = ps->vis[idx][off + i];
            if (dspvis_active()) {
                static long lg8[VIS_MAX_BARS];
                static ULONG last_measure;
                int r;
                /* now and then, time one DSP frame for DSPMonitor */
                if (meter && (!meter->dsp_us_per_frame || tick_count - last_measure > 25 * 30)) {
                    ULONG us;
                    eclock();
                    us = dspvis_measure(vis_window, vis.edge, vis.nbars, eclock, eclock_freq);
                    if (us) meter->dsp_us_per_frame = us;
                    last_measure = tick_count;
                }
                r = dspvis_frame(vis_window, vis.edge, vis.nbars, lg8);
                if (r > 0) {
                    vis_update_levels(&vis, lg8);
                    dsp_results++;
                }
                else if (r < 0) {
                    aw_strlcpy(dsp_note, "DSP stopped answering - using the CPU", sizeof(dsp_note));
                    decoder_note = 100;
                    vis_update_spectrum(&vis, vis_window);
                }
            } else {
#if defined(__mc68000__) && !defined(AW_EMU68) && !defined(__AROS__)
                /* 68k and Vampire: the FFT every other picture at 25 a
                   second. With a PowerPC card doing the decoding or the
                   drawing, the 68k has the time for one every picture: the
                   bars then follow the beat as closely as on OS4 and MorphOS */
                vis_half_fft = !app.slowfps && !(ppc_gfx && app.ppcgfx && hq_active) &&
                               strcmp(disp_decoder, "PPC") != 0;
#endif
                vis_update_spectrum(&vis, vis_window);
            }
        } else
            vis_update_fall(&vis);
    } else if (disp_state == PS_PAUSED || disp_state == PS_BUFFERING || disp_state == PS_CONNECTING) {
        for (i = 0; i < VIS_SAMPLES; i++) vis_window[i] = 0;
        vis_update_fall(&vis);
    } else {
        /* nothing playing: let everything fall and stay still */
        for (i = 0; i < VIS_SAMPLES; i++) vis_window[i] = 0;
        vis_update_fall(&vis);
    }
}

static void start_timer(void)
{
    if (!timereq || timer_pending) return;
    timereq->tr_node.io_Command = TR_ADDREQUEST;
    timereq->tr_time.tv_secs = 0;
    {
        /* keep to a steady beat: the next tick is due one period after the
           last one was due, however long this one's work took */
        static ULONG due;
        static int have_due;
        ULONG us = (disp_state == PS_PLAYING || app.win->Flags & WFLG_WINDOWACTIVE) ? 40000 : 80000;
        if (eclock_freq) {
            ULONG now = eclock(), period = (ULONG)((unsigned long long)us * eclock_freq / 1000000UL);
            LONG left;
            if (!have_due || (LONG)(now - due) > (LONG)(period * 2)) due = now;   /* fell far behind: start again */
            due += period;
            have_due = 1;
            left = (LONG)(due - now);
            us = left <= 0 ? 2000 : ticks_us((ULONG)left);
            if (us < 2000) us = 2000;
        }
        timereq->tr_time.tv_micro = us;
    }
    SendIO((struct IORequest *)timereq);
    timer_pending = TRUE;
}

/* ------------------------------------------------------------------ */
/* playback control                                                     */
/* ------------------------------------------------------------------ */

static BOOL hqual_set(void);
static void hqual_warn(void);

void app_play(LONG index)
{
    struct PlItem *it;
    if (app.pl.count == 0) {
        plwin_open();
        return;
    }
    if (index < 0) index = app.pl.count - 1;
    if (index >= app.pl.count) index = 0;
    it = pl_get(&app.pl, index);
    if (!it) return;
    app.cur = index;
    hqual_warn();
    aw_strlcpy(disp_title, it->name, AW_STR);
    disp_artist[0] = 0;
    disp_title_w[0] = disp_artist_w[0] = 0;
    disp_msg[0] = 0;
    disp_elapsed = 0;
    disp_stream = strncmp(it->location, "http", 4) == 0;
    disp_state = PS_CONNECTING;
    player_command(&app.ps, PC_PLAY, it->location);
    plwin_update();
}

void app_stop(void)
{
    player_command(&app.ps, PC_STOP, NULL);
}

void app_playlist_changed(void)
{
    if (app.cur >= app.pl.count) app.cur = app.pl.count - 1;
    render();
}

void app_favs_changed(void)
{
    render();               /* the star */
}

static void play_pause(void)
{
    switch (disp_state) {
    case PS_PLAYING:
        if (disp_stream) app_stop();
        else player_command(&app.ps, PC_PAUSE, NULL);
        break;
    case PS_PAUSED:
        player_command(&app.ps, PC_RESUME, NULL);
        break;
    case PS_CONNECTING:
    case PS_BUFFERING:
        app_stop();
        break;
    default:
        app_play(app.cur < 0 ? 0 : app.cur);
        break;
    }
}

static void next_track(int dir)
{
    if (app.pl.count == 0) { plwin_open(); return; }
    if (dir < 0 && !disp_stream && disp_elapsed > 3 &&
        (disp_state == PS_PLAYING || disp_state == PS_PAUSED)) {
        app_play(app.cur);             /* back to the start of this one */
        return;
    }
    if (app.shuffle && dir > 0 && app.pl.count > 1) app_play(random_track());
    else app_play(app.cur + dir);
}

static void toggle_fav(void)
{
    struct PlItem *it = pl_get(&app.pl, app.cur), *f;
    if (!it) return;
    f = pl_find(&app.favs, it->location);
    if (f) pl_remove(&app.favs, f);
    else {
        /* prefer the live title for streams? keep the station name */
        pl_add(&app.favs, it->location, it->name);
    }
    pl_save(&app.favs, FAVS_FILE);
    radiowin_favs_changed();
}

static void set_volume(int v)
{
    if (v < 0) v = 0;
    if (v > 64) v = 64;
    if (v == app.volume) return;
    app.volume = v;
    app.ps.volume = v;
    render();
}

static int pending_seek_pm = -1;   /* after a decoder switch: where to go back to */

/* "please wait" while mhimdev starts the DSP: the Amiga barely moves for
   ~12 s, so the window has to be up before it begins */
static struct Window *warm_win;

static void warmup_window(int want)
{
    if (want && !warm_win && app.scr) {
        static const char *l1 = "Please wait, starting the DSP MPEG decoder";
        static const char *l2 = "(about 12 seconds)...";
        struct RastPort *r, mr;
        /* a window draws in the system's default font, which may be wider
           than the screen's: measure with that one */
        struct TextFont *tf = ((struct GfxBase *)GfxBase)->DefaultFont;
        WORD fh = tf ? tf->tf_YSize : 8, tw, tw2, ww, wh;
        InitRastPort(&mr);
        if (tf) SetFont(&mr, tf);
        tw = TextLength(&mr, (STRPTR)l1, strlen(l1));
        tw2 = TextLength(&mr, (STRPTR)l2, strlen(l2));
        if (tw2 > tw) tw = tw2;
        ww = tw + 40 + app.scr->WBorLeft + app.scr->WBorRight;
        wh = app.scr->WBorTop + app.scr->Font->ta_YSize + 1 + fh * 2 + 30 + app.scr->WBorBottom;
        warm_win = OpenWindowTags(NULL,
            WA_Left, (app.scr->Width - ww) / 2, WA_Top, (app.scr->Height - wh) / 2,
            WA_Width, ww, WA_Height, wh,
            WA_Title, (ULONG)"AmiWave", WA_PubScreen, (ULONG)app.scr,
            WA_DragBar, TRUE, WA_DepthGadget, FALSE, WA_Activate, FALSE,
            WA_SmartRefresh, TRUE, WA_RMBTrap, TRUE, TAG_DONE);
        if (warm_win) {
            WORD y = warm_win->BorderTop + 10 + (tf ? tf->tf_Baseline : 6);
            r = warm_win->RPort;
            if (tf) SetFont(r, tf);
            SetAPen(r, 1);
            Move(r, (ww - TextLength(r, (STRPTR)l1, strlen(l1))) / 2, y);
            Text(r, (STRPTR)l1, strlen(l1));
            Move(r, (ww - TextLength(r, (STRPTR)l2, strlen(l2))) / 2, y + fh + 4);
            Text(r, (STRPTR)l2, strlen(l2));
        }
        app.ps.mhi_warmup_shown = 1;    /* even if it didn't open: don't hold the player */
    } else if (!want && warm_win) {
        CloseWindow(warm_win);
        warm_win = NULL;
    }
}

/* The song clock. The player reports where playback is when a second
   ticks over, but in bursts: AHI buffers come back every tenth of a second
   or so, MHI drivers hand theirs back in batches. So the display runs on
   our own clock from the last report, never goes backwards, never gets
   more than two seconds ahead of the player, and takes a report that is
   far off (a seek, a new track) as it is. */
static ULONG clk_rep_ms, clk_rep_t, clk_shown_ms;
static int clk_running;

static void clock_report(ULONG ms, int playing)
{
    ULONG now = eclock();
    if (ms + 1500 < clk_shown_ms || ms > clk_shown_ms + 1500) clk_shown_ms = ms;   /* a jump */
    clk_rep_ms = ms;
    clk_rep_t = now;
    clk_running = playing;
}

static ULONG clock_now(void)
{
    if (clk_running && eclock_freq) {
        ULONG est = clk_rep_ms + ticks_us(eclock() - clk_rep_t) / 1000;
        if (est > clk_rep_ms + 2000) est = clk_rep_ms + 2000;
        if (est > clk_shown_ms) clk_shown_ms = est;
    } else if (clk_rep_ms > clk_shown_ms)
        clk_shown_ms = clk_rep_ms;
    return clk_shown_ms;
}

static void status_changed(void)
{
    struct PlayerShared *ps = &app.ps;
    int finished;
    ObtainSemaphore(&ps->lock);
    disp_state = ps->state;
    if (ps->title[0]) aw_strlcpy(disp_title, ps->title, AW_STR);
    aw_strlcpy(disp_artist, ps->artist, AW_STR);
    if (ps->title[0]) aw_strlcpy(disp_title_w, ps->title_w, AW_STR);
    aw_strlcpy(disp_artist_w, ps->artist_w, AW_STR);
    aw_strlcpy(disp_msg, ps->message, AW_STR);
    {   /* a new report, or playing / pausing: the clock starts from here */
        static ULONG last_ms = ~0UL;
        static int last_play = -1;
        int play = ps->state == PS_PLAYING;
        if (ps->elapsed_ms != last_ms || play != last_play) {
            /* on pausing, keep what was shown rather than the last report */
            clock_report(play || ps->elapsed_ms > clk_shown_ms + 1500 || ps->elapsed_ms + 1500 < clk_shown_ms
                         ? ps->elapsed_ms : clk_shown_ms, play);
            last_ms = ps->elapsed_ms;
            last_play = play;
        }
    }
    disp_elapsed = clock_now() / 1000;
    disp_duration = ps->duration;
    disp_seekable = ps->seekable;
    disp_bitrate = ps->bitrate;
    disp_rate = ps->samplerate;
    disp_stream = ps->is_stream;
    aw_strlcpy(disp_decoder, ps->decoder, sizeof(disp_decoder));
    aw_strlcpy(disp_mhi_note, ps->mhi_note, sizeof(disp_mhi_note));
    aw_strlcpy(disp_mhi_times, ps->mhi_times, sizeof(disp_mhi_times));
    finished = ps->finished;
    ps->finished = 0;
    ps->title[0] = 0;          /* only take new titles */
    ReleaseSemaphore(&ps->lock);
    warmup_window(ps->mhi_warmup);

    if (app.winstyle == WS_STANDARD && app.win) {
        const char *t = disp_title[0] ? disp_title : NULL;
        strcpy(wintitle, "AmiWave");
        if (t) { strcat(wintitle, " - "); strncat(wintitle, t, AW_STR - 1); }
        SetWindowTitles(app.win, (UBYTE *)wintitle, (UBYTE *)~0);
    }

    if (pending_seek_pm >= 0) {
        if (disp_state == PS_PLAYING && disp_seekable) {
            app.ps.cmd_seek = pending_seek_pm;
            player_command(&app.ps, PC_SEEK, NULL);
            pending_seek_pm = -1;
        } else if (disp_state == PS_ERROR || (disp_state == PS_STOPPED && finished))
            pending_seek_pm = -1;
    }
    if (finished && app.pl.count > 0) {
        if (app.shuffle && app.pl.count > 1) app_play(random_track());
        else if (app.repeat || app.cur + 1 < app.pl.count) app_play(app.cur + 1);
    }
}

/* ------------------------------------------------------------------ */
/* input                                                                */
/* ------------------------------------------------------------------ */

static int hit(WORD x, WORD y)
{
    int i;
    for (i = 0; i < NBUTTONS; i++) {
        LONG dx = x - lay.btn[i].cx, dy = y - lay.btn[i].cy, r = lay.btn[i].r + 2;
        if (dx * dx + dy * dy <= r * r) return i;
    }
    return -1;
}

/* ------------------------------------------------------------------ */
/* settings that the keys, buttons and menus share                      */
/* ------------------------------------------------------------------ */

static void sync_menus(void);

static void dsp_share(void);

/* starts what's playing again (with another decoder or driver); a file
   comes back to the same place */
static void restart_current(void)
{
    if ((disp_state == PS_PLAYING || disp_state == PS_PAUSED) && app.pl.count > 0) {
        pending_seek_pm = (!disp_stream && disp_seekable && disp_duration)
                        ? (int)(disp_elapsed * 1000 / disp_duration) : -1;
        app_play(app.cur);
    }
}

/* dsp3210mpeg.device plays at the full rate (HQUAL), which Paula can't keep up
   with on a 15 kHz screen mode: every sample twice, half the speed */
#define HQUAL_NOTE "HQUAL: half speed unless Paula sound to AHI is on"
static BOOL hqual_set(void)
{
    char v[64], *p;
    if (GetVar((STRPTR)"DSP3210MPEG", (STRPTR)v, sizeof(v), GVF_GLOBAL_ONLY) <= 0) return FALSE;
    for (p = v; *p; p++) if (*p >= 'a' && *p <= 'z') *p -= 32;
    for (p = v; (p = strstr(p, "HQUAL")) != NULL; p += 5)
        if ((p == v || p[-1] == ' ' || p[-1] == ',') && (p[5] <= ' ' || p[5] == ',')) return TRUE;
    return FALSE;
}

/* said once, when something is played that way */
static void hqual_warn(void)
{
    static BOOL said;
    if (said || paula2ahi || app.decoder != DEC_MHI || !mhi_drives_dsp(app.ps.mhi_driver) || !hqual_set()) return;
    said = TRUE;
    aw_strlcpy(dsp_note, HQUAL_NOTE, sizeof(dsp_note));
    decoder_note = 200;
    aw_log_line("dsp3210mpeg has HQUAL and plays through Paula: at half speed on a 15 kHz screen mode. Settings / Paula sound to AHI helps");
}

/* (envwin.c) the variables mhimdev and its device read were changed. They read
   them only when they are opened: open them again, now if they are playing */
void app_mhi_env_changed(void)
{
    if (!paula2ahi && hqual_set()) {
        struct EasyStruct es;
        es.es_StructSize = sizeof(es);
        es.es_Flags = 0;
        es.es_Title = (STRPTR)"AmiWave";
        es.es_TextFormat = (STRPTR)"HQUAL: dsp3210mpeg plays at the full sample rate.\n"
                                   "Paula can't keep up with that on a 15 kHz screen mode:\n"
                                   "the music would play at about half speed.\n\n"
                                   "Turn on \"Paula sound to AHI\"?";
        es.es_GadgetFormat = (STRPTR)"Turn it on|Leave it off";
        if (EasyRequestArgs(app.win, &es, NULL, NULL) == 1) {
            char err[64];
            err[0] = 0;
            paula2ahi_failed = 0;
            paula2ahi = p2a_enable(1, err, sizeof(err)) ? 1 : 0;
            if (!paula2ahi) {
                aw_strlcpy(dsp_note, "Paula to AHI: ", sizeof(dsp_note));
                strncat(dsp_note, err, sizeof(dsp_note) - strlen(dsp_note) - 1);
                decoder_note = 125;
            }
            sync_menus();
        }
    }
    app.ps.mhi_reopen = 1;
    app.ps.dsp_off = 0;
    if (app.decoder != DEC_MHI || !mhi_drives_dsp(app.ps.mhi_driver)) return;
    if (disp_state == PS_PLAYING || disp_state == PS_PAUSED) restart_current();
    else player_command(&app.ps, PC_STOP, NULL);        /* lets go of the kept one */
}

static int dsp_share_due;      /* ticks until dsp_share(), after leaving MHI */

/* decoders that may want the DSP3210 themselves */
#define USES_DSP(d) ((d) == DEC_MHI || (d) == DEC_DSP)

static void set_decoder(int dec)
{
    BOOL changed = dec != app.decoder, from_mhi = USES_DSP(app.decoder) && !USES_DSP(dec);
    BOOL playing = disp_state == PS_PLAYING || disp_state == PS_PAUSED;    /* before restart_current */
    dsp_note[0] = 0;
    if (app.ps.dsp_off) {                       /* given up on: chosen again, it is tried again */
        app.ps.dsp_off = 0;
        if (USES_DSP(dec)) changed = TRUE;
    }
    app.decoder = dec;
    app.ps.decoder_pref = dec;
    decoder_note = 75;
    sync_menus();
    if (dec == DEC_DSP) dspvis_close();        /* the player's DSP decoder needs it */
    if (changed) restart_current();
    if (from_mhi) {
        /* the player keeps mhimdev's decoder (and the DSP) until it hears
           of the change: let it go first, then take the DSP back */
        if (!playing) player_command(&app.ps, PC_STOP, NULL);
        dsp_share_due = 25;
    } else
        dsp_share();
}

/* ASL requester for the MHI driver, starting in LIBS:MHI/ */
static BOOL choose_mhi_driver(void)
{
#ifdef __mc68000__
    struct FileRequester *fr;
    BOOL ok = FALSE;
    char drawer[256] = "LIBS:MHI", file[108] = "";
    if (app.ps.mhi_driver[0]) {
        const char *f = FilePart((STRPTR)app.ps.mhi_driver);
        LONG n = f - app.ps.mhi_driver;
        aw_strlcpy(file, f, sizeof(file));
        if (n > 0) {
            if (n > (LONG)sizeof(drawer) - 1) n = sizeof(drawer) - 1;
            memcpy(drawer, app.ps.mhi_driver, n);
            drawer[n] = 0;
        }
    }
    {   /* a size and place of its own: from the borderless window (no title
           bar) ASL worked one out that left only its gadgets showing */
        WORD rw = 340, rh = app.scr->Height * 6 / 10, rl, rt;
        if (rh < 200) rh = 200;
        if (rh > app.scr->Height - 20) rh = app.scr->Height - 20;
        rl = app.win->LeftEdge + 20;
        rt = app.win->TopEdge + 10;
        if (rl + rw > app.scr->Width) rl = app.scr->Width - rw;
        if (rt + rh > app.scr->Height) rt = app.scr->Height - rh;
        if (rl < 0) rl = 0;
        if (rt < app.scr->BarHeight + 1) rt = app.scr->BarHeight + 1;
        fr = AllocAslRequestTags(ASL_FileRequest,
                             ASLFR_InitialLeftEdge, rl, ASLFR_InitialTopEdge, rt,
                             ASLFR_InitialWidth, rw, ASLFR_InitialHeight, rh,
                             ASLFR_TitleText, AWT "Choose the MHI driver",
                             ASLFR_InitialDrawer, AWT drawer,
                             ASLFR_InitialFile, AWT file,
                             ASLFR_InitialPattern, AWT "mhi#?.library",
                             ASLFR_DoPatterns, TRUE,
                             ASLFR_RejectIcons, TRUE,
                             ASLFR_Window, AWT app.win,
                             ASLFR_SleepWindow, TRUE,
                             TAG_DONE);
    }
    if (!fr) return FALSE;
    if (AslRequest(fr, NULL) && fr->fr_File && fr->fr_File[0]) {
        char path[256];
        aw_strlcpy(path, (char *)fr->fr_Drawer, sizeof(path));
        if (AddPart((STRPTR)path, fr->fr_File, sizeof(path))) {
            ObtainSemaphore(&app.ps.lock);
            aw_strlcpy(app.ps.mhi_driver, path, sizeof(app.ps.mhi_driver));
            ReleaseSemaphore(&app.ps.lock);
            ok = TRUE;
        }
    }
    FreeAslRequest(fr);
    return ok;
#else
    return FALSE;
#endif
}

/* With an MHI driver the DSP visualiser has no samples to look at, and
   the driver may want the DSP itself (dsp3210mpeg's mhimdev.library
   does), so the visualiser lets go of the DSP until the decoder changes. */
static void dsp_share(void)
{
    /* close even if the visualiser isn't running: it may still hold the
       device open (exclusively) after a half-finished start */
    if (USES_DSP(app.decoder)) dspvis_close();
    else if (app.dspvis && !dsp_guest && !dspvis_active()) {
        char err[128];
        if (!dspvis_open(err)) app.dspvis = 0;
    }
}

/* DSP Fractal and DSP Galaxy (tools/fractals.c, galaxy.c): lends it the DSP while it runs, and
   tells it 25 times a second how much bass is playing now */
static void meter_guest(void)
{
    struct PlayerShared *ps = &app.ps;
    static ULONG last_beat, still, idle, last_listen, deaf = 1000;
    int was = dsp_guest;
    ULONG b = meter->guest_beat, bass = 0;

    if (b != last_beat) { last_beat = b; still = 0; }
    else if (still < 1000) still++;
    dsp_guest = b != 0 && still < 75;               /* 3 seconds without a word: it has gone */
    if (meter->listener_beat != last_listen) { last_listen = meter->listener_beat; deaf = 0; }
    else if (deaf < 1000) deaf++;
    beat_heard = dsp_guest || (last_listen && deaf < 75);
    if (b && !dsp_guest) { Forbid(); if (meter->guest_beat == b) meter->guest_dsp = meter->guest_beat = 0; Permit(); }
    if (dsp_guest && dspvis_active()) dspvis_close();
    if (was && !dsp_guest) dsp_share_due = 5;       /* (it may still be closing the device) */

    /* the player wants the DSP from just before a track until a second after the last */
    /* (an MHI driver only if it is the DSP's own: with mhiz3660 the DSP is free) */
    if ((app.decoder == DEC_DSP || (app.decoder == DEC_MHI && mhi_drives_dsp(ps->mhi_driver))) &&
        disp_state != PS_STOPPED && disp_state != PS_ERROR) idle = 0;
    else if (++idle > 25) ps->dsp_want = 0;
    meter->dsp_wanted = ps->dsp_want;
    meter->playing = disp_state == PS_PLAYING;
    meter->mhi_dsp = app.decoder == DEC_MHI && mhi_drives_dsp(ps->mhi_driver) && disp_state == PS_PLAYING &&
                     (strncmp(disp_decoder, "MHI", 3) == 0 || strcmp(disp_decoder, "DSP decoding") == 0);
    if (!beat_heard) return;

    if (disp_state != PS_PLAYING) ;
    else if (strncmp(disp_decoder, "MHI", 3) == 0 || strcmp(disp_decoder, "DSP decoding") == 0) {
        if (mhi_spectrum_fresh()) {                 /* the lowest bins, log2 * 8 -> linear */
            unsigned g0 = ps->mhi_lg[0], g1 = ps->mhi_lg[1], g = g0 > g1 ? g0 : g1;
            bass = ((8 + (g & 7)) << (g >> 3)) >> 3;
        }
    } else {
        /* the samples being heard: 8 averaged to one, then only what is
           below some 150 Hz, and the mean of that */
        static LONG low;
        int idx = ps->vis_idx;
        ULONG frames = ps->vis_frames[idx], rate = disp_rate ? disp_rate : 44100, n = rate / 25, off = 0, i;
        if (n > 4096) n = 4096;
        eclock();
        if (eclock_freq && TimerBase)
            off = (ULONG)((unsigned long long)(eclock() - ps->vis_t0) * rate / eclock_freq);
        if (frames >= n && n >= 8) {
            const WORD *p;
            LONG sum = 0;
            if (off > frames - n) off = frames - n;
            p = &ps->vis[idx][off];
            for (i = n >> 3; i; i--, p += 8) {
                LONG v = (LONG)p[0] + p[1] + p[2] + p[3] + p[4] + p[5] + p[6] + p[7];
                low += (v - low) >> (rate > 30000 ? 3 : 2);
                sum += (low < 0 ? -low : low) >> 3;
            }
            bass = (ULONG)sum / (n >> 3);
        }
    }
    if (bass > 65535) bass = 65535;
    meter->bass[(meter->bass_seq + 1) & 7] = (UWORD)bass;
    meter->bass_seq++;
}

static void set_dspvis(int on)
{
    app.dspvis = on;
    if (on && USES_DSP(app.decoder)) {
        aw_strlcpy(dsp_note, app.decoder == DEC_DSP ? "DSP visualiser: the DSP is decoding" : "DSP visualiser: after MHI", sizeof(dsp_note));
    } else if (on && dsp_guest) {
        aw_strlcpy(dsp_note, "DSP visualiser: after DSP Fractal or Galaxy", sizeof(dsp_note));
    } else if (on) {
        char err[128];
        if (dspvis_open(err)) aw_strlcpy(dsp_note, "Visualiser: DSP3210", sizeof(dsp_note));
        else {
            aw_strlcpy(dsp_note, "DSP: ", sizeof(dsp_note));
            strncat(dsp_note, err, sizeof(dsp_note) - 6);
            app.dspvis = 0;
        }
    } else {
        dspvis_close();
        aw_strlcpy(dsp_note, "Visualiser: CPU", sizeof(dsp_note));
    }
    decoder_note = 75;
    sync_menus();
}

static void set_visoff(void)
{
    app.visoff = 1;
    hq_force_full = 1;
    aw_strlcpy(dsp_note, "Visualiser: off", sizeof(dsp_note));
    decoder_note = 60;
    sync_menus();
}

static void set_slowfps(int on)
{
    app.slowfps = on;
    aw_strlcpy(dsp_note, on ? "Frame rate: 12 per second" : "Frame rate: 25 per second", sizeof(dsp_note));
    decoder_note = 60;
    sync_menus();
}

static void set_ppcgfx(int on)
{
    app.ppcgfx = on;
    hq_force_full = 1;
    if (on) ppc_gfx_failed = FALSE;
    if (!on && ppc_gfx) { ppcgfx_close(ppc_gfx); ppc_gfx = NULL; }
    if (on && !hq_active) aw_strlcpy(dsp_note, "PPC drawing works with smooth graphics", sizeof(dsp_note));
    else aw_strlcpy(dsp_note, on ? "Drawing: PowerPC" : "Drawing: 68k", sizeof(dsp_note));
    decoder_note = 75;
    sync_menus();
}

static void set_hq(int on)
{
    hq_force_full = 1;
    app.hq = on;
    hq_active = (on || skin_mode) && hq_possible();
    if (!hq_active) { hq_free(); ppcgfx_free(ppc_gfx); }
    aw_strlcpy(dsp_note, !on ? "Graphics: classic (fewer colours)" :
               hq_active ? "Graphics: smooth true colour" : "Smooth graphics need a 15/16/24-bit RTG screen",
               sizeof(dsp_note));
    decoder_note = 75;
    sync_menus();
    /* a skin showing stays: the setting is for AmiWave's own look, used
       when the skin is set to None */
    if (skin_mode)
        aw_strlcpy(dsp_note, !on ? "Classic graphics: used without a skin" : "Smooth graphics: used without a skin", sizeof(dsp_note));
}

static void set_theme(int t)
{
    app.theme = t % NTHEMES;
    obtain_pens();
    sync_menus();
}

static void set_mode(int m)
{
    static const char *led[3] = { "LED spectrum", "LED mirror", "LED scope" };
    BOOL was_bb = IS_BB(app.mode);
    if (app.visoff) { app.visoff = 0; m = app.mode; hq_force_full = 1; }
    app.mode = (m % NMODES + NMODES) % NMODES;
    if (was_bb != IS_BB(app.mode)) setup_vis();
    hq_force_full = 1;
    aw_strlcpy(dsp_note, "Visualiser: ", sizeof(dsp_note));
    strncat(dsp_note, IS_BB(app.mode) ? viz_style_names[BB_STYLE(app.mode)] : led[app.mode], sizeof(dsp_note) - 13);
    decoder_note = 60;
    if (skin_mode) {
        /* in a skin: LED spectrum / mirror become its analyser, LED scope its scope */
        sk_vis = IS_BB(app.mode) ? SKV_STYLE + BB_STYLE(app.mode) - 1 : app.mode == MODE_SCOPE ? 1 : 0;
        render();
    }
    sync_menus();
}

/* ------------------------------------------------------------------ */
/* menus (right mouse button)                                           */
/* ------------------------------------------------------------------ */

#define MAX_SKINS 24
static char skin_list[MAX_SKINS][48];
static int nskins;
static void set_skin(const char *name);
static void skin_title(char *out, const char *n, int size);
enum {
    MI_ABOUT = 1, MI_PLAYLIST, MI_RADIO, MI_ADDFILES, MI_QUIT,
    MI_PLAYPAUSE, MI_STOP, MI_NEXT, MI_PREV, MI_FAV, MI_VOLUP, MI_VOLDOWN,
    MI_DEC_AUTO, MI_DEC_68K, MI_DEC_PPC, MI_DEC_MHI, MI_DEC_ZZ9K, MI_DEC_DSP, MI_DEC_MPEGA, MI_MHI_DRIVER,
    MI_DSPVIS,
    MI_MODE_SPECTRUM, MI_MODE_MIRROR, MI_MODE_SCOPE,
    MI_MODE_BB, MI_MODE_LAST = MI_MODE_BB + VIZ_STYLES - 2,
    MI_THEME_0, MI_THEME_1, MI_THEME_2, MI_THEME_3,
    MI_WS_BORDERLESS, MI_WS_STANDARD, MI_HQ, MI_HQ_OFF, MI_VIS_OFF, MI_FPS_25, MI_FPS_12, MI_TIMINGS, MI_LOGWIN, MI_NET8, MI_NET16, MI_NET32, MI_NET64, MI_NET128, MI_PPCGFX, MI_DIRECT, MI_ARMGFX, MI_TITLEMOVE, MI_PAULA2AHI, MI_PAULA, MI_DSPHALF, MI_ENVWIN, MI_SNAPSHOT, MI_FIG0, MI_FIG1, MI_FIG2, MI_FIG3, MI_FIG4, MI_FIG5, MI_FIG10,
    MI_EQ0, MI_EQ_LAST = MI_EQ0 + NEQ - 1,
    MI_SKIN0, MI_SKIN_LAST = MI_SKIN0 + MAX_SKINS, MI_SKINSZ1, MI_SKINSZ15, MI_SKINSZ2, MI_SKINSMOOTH
};

#define MX(n, i) (~(1L << (i)) & ((1L << (n)) - 1))

static struct NewMenu newmenu[] = {
    { NM_TITLE, (STRPTR)"Project",              0, 0, 0, 0 },
    {  NM_ITEM, (STRPTR)"About AmiWave...",   (STRPTR)"?", 0, 0, (APTR)MI_ABOUT },
    {  NM_ITEM, NM_BARLABEL,                      0, 0, 0, 0 },
    {  NM_ITEM, (STRPTR)"Playlist...",        (STRPTR)"P", 0, 0, (APTR)MI_PLAYLIST },
    {  NM_ITEM, (STRPTR)"Radio stations...",  (STRPTR)"R", 0, 0, (APTR)MI_RADIO },
    {  NM_ITEM, (STRPTR)"Add files...",       (STRPTR)"O", 0, 0, (APTR)MI_ADDFILES },
    {  NM_ITEM, NM_BARLABEL,                      0, 0, 0, 0 },
    {  NM_ITEM, (STRPTR)"Quit",               (STRPTR)"Q", 0, 0, (APTR)MI_QUIT },

    { NM_TITLE, (STRPTR)"Playback",             0, 0, 0, 0 },
    {  NM_ITEM, (STRPTR)"Play / Pause",       (STRPTR)"Z", 0, 0, (APTR)MI_PLAYPAUSE },
    {  NM_ITEM, (STRPTR)"Stop",               (STRPTR)"S", 0, 0, (APTR)MI_STOP },
    {  NM_ITEM, (STRPTR)"Next",               (STRPTR)"N", 0, 0, (APTR)MI_NEXT },
    {  NM_ITEM, (STRPTR)"Previous",           (STRPTR)"B", 0, 0, (APTR)MI_PREV },
    {  NM_ITEM, NM_BARLABEL,                      0, 0, 0, 0 },
    {  NM_ITEM, (STRPTR)"Favourite",          (STRPTR)"F", 0, 0, (APTR)MI_FAV },
    {  NM_ITEM, NM_BARLABEL,                      0, 0, 0, 0 },
    {  NM_ITEM, (STRPTR)"Volume up",          (STRPTR)"+", 0, 0, (APTR)MI_VOLUP },
    {  NM_ITEM, (STRPTR)"Volume down",        (STRPTR)"-", 0, 0, (APTR)MI_VOLDOWN },

    { NM_TITLE, (STRPTR)"Settings",             0, 0, 0, 0 },
    {  NM_ITEM, (STRPTR)"MP3 decoder",          0, ONLY_68K, 0, 0 },
    {   NM_SUB, (STRPTR)"Auto",                 0, CHECKIT, MX(7, 0), (APTR)MI_DEC_AUTO },
    {   NM_SUB, (STRPTR)"68k",                  0, CHECKIT, MX(7, 1), (APTR)MI_DEC_68K },
    {   NM_SUB, (STRPTR)"PowerPC (WarpOS)",     0, CHECKIT | ONLY_PPC, MX(7, 2), (APTR)MI_DEC_PPC },
    {   NM_SUB, (STRPTR)"MHI hardware decoder", 0, CHECKIT, MX(7, 3), (APTR)MI_DEC_MHI },
    {   NM_SUB, (STRPTR)"ZZ9000 card (MP3, FLAC, Ogg)", 0, CHECKIT, MX(7, 4), (APTR)MI_DEC_ZZ9K },
    {   NM_SUB, (STRPTR)"68k + DSP3210 (MP3)",  0, CHECKIT | ONLY_DSP, MX(7, 5), (APTR)MI_DEC_DSP },
    {   NM_SUB, (STRPTR)"mpega.library (files)", 0, CHECKIT | ONLY_68K, MX(7, 6), (APTR)MI_DEC_MPEGA },
    {  NM_ITEM, (STRPTR)"MHI driver...",        0, ONLY_68K, 0, (APTR)MI_MHI_DRIVER },
    {  NM_ITEM, (STRPTR)"DSP3210 half quality (22 kHz)", 0, CHECKIT | MENUTOGGLE | ONLY_DSP, 0, (APTR)MI_DSPHALF },
    {  NM_ITEM, (STRPTR)"Equaliser",            0, 0, 0, 0 },
    {   NM_SUB, (STRPTR)"Flat",                 0, CHECKIT, MX(6, 0), (APTR)(MI_EQ0 + 0) },
    {   NM_SUB, (STRPTR)"Bass boost",           0, CHECKIT, MX(6, 1), (APTR)(MI_EQ0 + 1) },
    {   NM_SUB, (STRPTR)"Treble boost",         0, CHECKIT, MX(6, 2), (APTR)(MI_EQ0 + 2) },
    {   NM_SUB, (STRPTR)"Loudness",             0, CHECKIT, MX(6, 3), (APTR)(MI_EQ0 + 3) },
    {   NM_SUB, (STRPTR)"Vocal",                0, CHECKIT, MX(6, 4), (APTR)(MI_EQ0 + 4) },
    {   NM_SUB, (STRPTR)"Rock",                 0, CHECKIT, MX(6, 5), (APTR)(MI_EQ0 + 5) },
    {  NM_ITEM, (STRPTR)"DSP3210 visualiser", (STRPTR)"V", CHECKIT | MENUTOGGLE | ONLY_DSP, 0, (APTR)MI_DSPVIS },
    {  NM_ITEM, NM_BARLABEL,                      0, 0, 0, 0 },
    {  NM_ITEM, (STRPTR)"Visualiser",           0, 0, 0, 0 },
    {   NM_SUB, (STRPTR)"Off (saves CPU)",      0, CHECKIT, MX(22, 0), (APTR)MI_VIS_OFF },
    {   NM_SUB, (STRPTR)"LED spectrum",         0, CHECKIT, MX(22, 1), (APTR)MI_MODE_SPECTRUM },
    {   NM_SUB, (STRPTR)"LED mirror",           0, CHECKIT, MX(22, 2), (APTR)MI_MODE_MIRROR },
    {   NM_SUB, (STRPTR)"LED scope",            0, CHECKIT, MX(22, 3), (APTR)MI_MODE_SCOPE },
    {   NM_SUB, (STRPTR)"Spectrum bars",         0, CHECKIT, MX(22, 4), (APTR)(MI_MODE_BB + 0) },
    {   NM_SUB, (STRPTR)"Mirror",                0, CHECKIT, MX(22, 5), (APTR)(MI_MODE_BB + 1) },
    {   NM_SUB, (STRPTR)"Glass tubes",           0, CHECKIT, MX(22, 6), (APTR)(MI_MODE_BB + 2) },
    {   NM_SUB, (STRPTR)"LED blocks",            0, CHECKIT, MX(22, 7), (APTR)(MI_MODE_BB + 3) },
    {   NM_SUB, (STRPTR)"Mountain",              0, CHECKIT, MX(22, 8), (APTR)(MI_MODE_BB + 4) },
    {   NM_SUB, (STRPTR)"Oscilloscope",          0, CHECKIT, MX(22, 9), (APTR)(MI_MODE_BB + 5) },
    {   NM_SUB, (STRPTR)"Radial burst",          0, CHECKIT, MX(22, 10), (APTR)(MI_MODE_BB + 6) },
    {   NM_SUB, (STRPTR)"Pulse rings",           0, CHECKIT, MX(22, 11), (APTR)(MI_MODE_BB + 7) },
    {   NM_SUB, (STRPTR)"Moving circles",        0, CHECKIT, MX(22, 12), (APTR)(MI_MODE_BB + 8) },
    {   NM_SUB, (STRPTR)"Fine analyzer",         0, CHECKIT, MX(22, 13), (APTR)(MI_MODE_BB + 9) },
    {   NM_SUB, (STRPTR)"Classic (peak drop)",   0, CHECKIT, MX(22, 14), (APTR)(MI_MODE_BB + 10) },
    {   NM_SUB, (STRPTR)"Bars + reflection",     0, CHECKIT, MX(22, 15), (APTR)(MI_MODE_BB + 11) },
    {   NM_SUB, (STRPTR)"Dot matrix",            0, CHECKIT, MX(22, 16), (APTR)(MI_MODE_BB + 12) },
    {   NM_SUB, (STRPTR)"Waterfall",             0, CHECKIT, MX(22, 17), (APTR)(MI_MODE_BB + 13) },
    {   NM_SUB, (STRPTR)"Stereo L / R",          0, CHECKIT, MX(22, 18), (APTR)(MI_MODE_BB + 14) },
    {   NM_SUB, (STRPTR)"VU meters",             0, CHECKIT, MX(22, 19), (APTR)(MI_MODE_BB + 15) },
    {   NM_SUB, (STRPTR)"Ring spectrum",         0, CHECKIT, MX(22, 20), (APTR)(MI_MODE_BB + 16) },
    {   NM_SUB, (STRPTR)"Particles",             0, CHECKIT, MX(22, 21), (APTR)(MI_MODE_BB + 17) },
    {  NM_ITEM, (STRPTR)"Colours",              0, 0, 0, 0 },
    {   NM_SUB, (STRPTR)"Sunset",               0, CHECKIT, MX(4, 0), (APTR)MI_THEME_0 },
    {   NM_SUB, (STRPTR)"Ocean",                0, CHECKIT, MX(4, 1), (APTR)MI_THEME_1 },
    {   NM_SUB, (STRPTR)"Fire",                 0, CHECKIT, MX(4, 2), (APTR)MI_THEME_2 },
    {   NM_SUB, (STRPTR)"Amiga",                0, CHECKIT, MX(4, 3), (APTR)MI_THEME_3 },
    {  NM_ITEM, NM_BARLABEL,                      0, 0, 0, 0 },
    {  NM_ITEM, (STRPTR)"Window",               0, 0, 0, 0 },
    {   NM_SUB, (STRPTR)"AmiWave style",        0, CHECKIT, MX(2, 0), (APTR)MI_WS_BORDERLESS },
    {   NM_SUB, (STRPTR)"Standard window",      0, CHECKIT, MX(2, 1), (APTR)MI_WS_STANDARD },
    {   NM_SUB, NM_BARLABEL,                    0, 0, 0, 0 },
    {   NM_SUB, (STRPTR)"Snapshot windows",     0, 0, 0, (APTR)MI_SNAPSHOT },
    {  NM_ITEM, (STRPTR)"Graphics",             0, 0, 0, 0 },
    {   NM_SUB, (STRPTR)"Smooth, true colour (RTG)", 0, CHECKIT, MX(2, 0), (APTR)MI_HQ },
    {   NM_SUB, (STRPTR)"Classic, fewer colours",    0, CHECKIT, MX(2, 1), (APTR)MI_HQ_OFF },
    {  NM_ITEM, (STRPTR)"Frame rate",           0, 0, 0, 0 },
    {   NM_SUB, (STRPTR)"25 per second",        0, CHECKIT, MX(2, 0), (APTR)MI_FPS_25 },
    {   NM_SUB, (STRPTR)"12 per second (saves CPU)", 0, CHECKIT, MX(2, 1), (APTR)MI_FPS_12 },
    {  NM_ITEM, (STRPTR)"Draw on the PowerPC",  0, CHECKIT | MENUTOGGLE | ONLY_PPC, 0, (APTR)MI_PPCGFX },
    {  NM_ITEM, (STRPTR)"Write straight to the screen", 0, CHECKIT | MENUTOGGLE | ONLY_68K, 0, (APTR)MI_DIRECT },
    {  NM_ITEM, (STRPTR)"Draw on the ZZ9000",   0, CHECKIT | MENUTOGGLE | ONLY_68K, 0, (APTR)MI_ARMGFX },
    {  NM_ITEM, (STRPTR)"Sound straight to Paula (no AHI)", 0, CHECKIT | MENUTOGGLE | ONLY_68K, 0, (APTR)MI_PAULA },
    {  NM_ITEM, (STRPTR)"Paula sound to AHI (DSP3210mpeg)", 0, CHECKIT | MENUTOGGLE | ONLY_68K, 0, (APTR)MI_PAULA2AHI },
    {  NM_ITEM, (STRPTR)"Figures under the buttons", 0, 0, 0, 0 },
    {   NM_SUB, (STRPTR)"Off",                  0, CHECKIT, MX(7, 0), (APTR)MI_FIG0 },
    {   NM_SUB, (STRPTR)"Every second",         0, CHECKIT, MX(7, 1), (APTR)MI_FIG1 },
    {   NM_SUB, (STRPTR)"Every 2 seconds",      0, CHECKIT, MX(7, 2), (APTR)MI_FIG2 },
    {   NM_SUB, (STRPTR)"Every 3 seconds",      0, CHECKIT, MX(7, 3), (APTR)MI_FIG3 },
    {   NM_SUB, (STRPTR)"Every 4 seconds",      0, CHECKIT, MX(7, 4), (APTR)MI_FIG4 },
    {   NM_SUB, (STRPTR)"Every 5 seconds",      0, CHECKIT, MX(7, 5), (APTR)MI_FIG5 },
    {   NM_SUB, (STRPTR)"Every 10 seconds",     0, CHECKIT, MX(7, 6), (APTR)MI_FIG10 },
    {  NM_ITEM, (STRPTR)"Move long titles",     0, CHECKIT | MENUTOGGLE, 0, (APTR)MI_TITLEMOVE },
    {  NM_ITEM, (STRPTR)"Show timings",         (STRPTR)"I", CHECKIT | MENUTOGGLE, 0, (APTR)MI_TIMINGS },
    {  NM_ITEM, (STRPTR)"Show log window",      0, CHECKIT | MENUTOGGLE, 0, (APTR)MI_LOGWIN },
    {  NM_ITEM, (STRPTR)"Network receive window", 0, 0, 0, 0 },
    /* (8 and 16 KB gave recoverable alerts when an https stream started) */
    {   NM_SUB, (STRPTR)"32 KB (normal)",       0, CHECKIT, MX(3, 0), (APTR)MI_NET32 },
    {   NM_SUB, (STRPTR)"64 KB",                0, CHECKIT, MX(3, 1), (APTR)MI_NET64 },
    {   NM_SUB, (STRPTR)"128 KB",               0, CHECKIT, MX(3, 2), (APTR)MI_NET128 },
    {  NM_ITEM, (STRPTR)"Environment variables...", 0, 0, 0, (APTR)MI_ENVWIN },

    {   NM_END, 0, 0, 0, 0, 0 }
};

static struct Menu *menustrip;
static APTR menu_vi;

/* set or clear the check mark of the item with this id */
static void check_item(struct Menu *m, ULONG id, BOOL on)
{
    for (; m; m = m->NextMenu) {
        struct MenuItem *it;
        for (it = m->FirstItem; it; it = it->NextItem) {
            struct MenuItem *sub;
            if ((ULONG)(aw_uptr)GTMENUITEM_USERDATA(it) == id) {
                if (on) it->Flags |= CHECKED; else it->Flags &= ~CHECKED;
            }
            for (sub = it->SubItem; sub; sub = sub->NextItem)
                if ((ULONG)(aw_uptr)GTMENUITEM_USERDATA(sub) == id) {
                    if (on) sub->Flags |= CHECKED; else sub->Flags &= ~CHECKED;
                }
        }
    }
}

static void sync_menus(void)
{
    int i;
    if (!menustrip || !app.win) return;
    ClearMenuStrip(app.win);
    for (i = 0; i < NDECODERS; i++) check_item(menustrip, MI_DEC_AUTO + i, app.decoder == i);
    check_item(menustrip, MI_DSPVIS, app.dspvis != 0);
    for (i = 0; i < NMODES; i++) check_item(menustrip, MI_MODE_SPECTRUM + i, !app.visoff && app.mode == i);
    check_item(menustrip, MI_VIS_OFF, app.visoff != 0);
    check_item(menustrip, MI_FPS_25, !app.slowfps);
    check_item(menustrip, MI_FPS_12, app.slowfps != 0);
    check_item(menustrip, MI_HQ_OFF, app.hq == 0);
    check_item(menustrip, MI_TIMINGS, app.timings != 0);
    check_item(menustrip, MI_LOGWIN, log_win != 0);
    check_item(menustrip, MI_TITLEMOVE, title_move != 0);
    check_item(menustrip, MI_PAULA2AHI, paula2ahi != 0);
    check_item(menustrip, MI_PAULA, app.ps.paula != 0);
    check_item(menustrip, MI_DSPHALF, app.ps.dsp_half != 0);
    for (i = 0; i < 7; i++) check_item(menustrip, MI_FIG0 + i, fig_every == fig_choices[i]);
    for (i = 0; i < 5; i++) check_item(menustrip, MI_NET8 + i, src_rcvbuf_kb == (8 << i));
    check_item(menustrip, MI_PPCGFX, app.ppcgfx != 0);
    check_item(menustrip, MI_DIRECT, app.direct != 0);
    check_item(menustrip, MI_ARMGFX, app.armgfx != 0);
    for (i = 0; i < NEQ; i++) check_item(menustrip, MI_EQ0 + i, app.ps.mhi_eq == i);
    for (i = 0; i < NTHEMES; i++) check_item(menustrip, MI_THEME_0 + i, app.theme == i);
    check_item(menustrip, MI_WS_BORDERLESS, app.winstyle == WS_BORDERLESS);
    check_item(menustrip, MI_WS_STANDARD, app.winstyle == WS_STANDARD);
    check_item(menustrip, MI_HQ, app.hq != 0);
    {
        int k, found = 0;
        for (k = 0; k < nskins; k++) {
            int on = app.skin[0] && !strcmp(app.skin, skin_list[k]);
            check_item(menustrip, MI_SKIN0 + 1 + k, on);
            found |= on;
        }
        check_item(menustrip, MI_SKIN0, !found);
        check_item(menustrip, MI_SKINSZ1, app.skin_scale == 2);
        check_item(menustrip, MI_SKINSZ15, app.skin_scale == 3);
        check_item(menustrip, MI_SKINSZ2, app.skin_scale == 4);
        check_item(menustrip, MI_SKINSMOOTH, skinwin_smooth != 0);
    }
    ResetMenuStrip(app.win, menustrip);
}

/* the menus with the skins that are in PROGDIR:skins right now */
static struct NewMenu *menu_built;
static char skin_titles[MAX_SKINS][40];

static struct NewMenu *build_menu(void)
{
    int n = sizeof(newmenu) / sizeof(newmenu[0]), i, j, k = 0;
    struct NewMenu *m;
    skin_scan();                    /* new skins show up without a restart */
    m = AllocVec(sizeof(struct NewMenu) * (n + nskins + 7), MEMF_ANY | MEMF_CLEAR);
    if (!m) return NULL;
    for (i = 0; i < n; i++) {
        if (newmenu[i].nm_Type == NM_ITEM && newmenu[i].nm_Label != NM_BARLABEL &&
            !strcmp((const char *)newmenu[i].nm_Label, "Graphics")) {
            m[k].nm_Type = NM_ITEM; m[k].nm_Label = (STRPTR)"Winamp skin"; k++;
            m[k].nm_Type = NM_SUB; m[k].nm_Label = (STRPTR)"None (AmiWave look)";
            m[k].nm_Flags = CHECKIT; m[k].nm_MutualExclude = MX(nskins + 1, 0);
            m[k].nm_UserData = (APTR)MI_SKIN0; k++;
            for (j = 0; j < nskins; j++) {
                skin_title(skin_titles[j], skin_list[j], sizeof(skin_titles[j]));
                m[k].nm_Type = NM_SUB; m[k].nm_Label = (STRPTR)skin_titles[j];
                m[k].nm_Flags = CHECKIT; m[k].nm_MutualExclude = MX(nskins + 1, j + 1);
                m[k].nm_UserData = (APTR)(aw_uptr)(MI_SKIN0 + 1 + j); k++;
            }
            m[k].nm_Type = NM_SUB; m[k].nm_Label = NM_BARLABEL; k++;
            {   /* the sizes: one of the three */
                static const char *const sz[3] = { "Normal size", "1.5x size", "Double size" };
                int z, b0 = nskins + 2;     /* after the skins and the bar */
                for (z = 0; z < 3; z++) {
                    m[k].nm_Type = NM_SUB; m[k].nm_Label = (STRPTR)sz[z];
                    m[k].nm_Flags = CHECKIT;
                    m[k].nm_MutualExclude = (7L << b0) & ~(1L << (b0 + z));
                    m[k].nm_UserData = (APTR)(aw_uptr)(MI_SKINSZ1 + z); k++;
                }
            }
            m[k].nm_Type = NM_SUB; m[k].nm_Label = (STRPTR)"Smooth when bigger";
            m[k].nm_Flags = CHECKIT | MENUTOGGLE; m[k].nm_UserData = (APTR)MI_SKINSMOOTH; k++;
        }
        m[k++] = newmenu[i];
    }
    return m;
}

static void setup_menus(void)
{
    menu_vi = GetVisualInfo(app.scr, TAG_DONE);
    if (!menu_vi) return;
    menu_built = build_menu();
    menustrip = CreateMenus(menu_built ? menu_built : newmenu, GTMN_FrontPen, 0, TAG_DONE);
    if (!menustrip) return;
    if (!LayoutMenus(menustrip, menu_vi, GTMN_NewLookMenus, TRUE, TAG_DONE)) {
        FreeMenus(menustrip);
        menustrip = NULL;
        return;
    }
    SetMenuStrip(app.win, menustrip);
    sync_menus();
}

static void free_menus(void)
{
    if (menustrip) {
        if (app.win) ClearMenuStrip(app.win);
        FreeMenus(menustrip);
        menustrip = NULL;
    }
    if (menu_vi) {
        FreeVisualInfo(menu_vi);
        menu_vi = NULL;
    }
    if (menu_built) {
        FreeVec(menu_built);
        menu_built = NULL;
    }
}

static void about(void)
{
    struct EasyStruct es;
    char body[800];
    char dec[24];
    aw_strlcpy(dec, disp_decoder[0] ? disp_decoder : "-", sizeof(dec));
    sprintf(body,
            "AmiWave " AW_VERSION " (" AW_DATE AW_BUILD ")\n"
            "Streaming radio and MP3 player\n"
            "This build: " AW_SYSTEM ", " AW_CPU "\n\n"
#ifdef AW_NO_PPC
            "MP3 decoding: libmad (GPL)\n"
#else
            "MP3 decoding: libmad (GPL), on 68k or PowerPC (WarpOS)\n"
#endif
            "Visualiser: %s\n"
            "Current decoder: %s\n\n"
            "DSP3210 support uses the drivers by Thomas Winischhofer.\n"
            "ARM support with assistance from Dimitris Panokostas.\n"
            "Thanks to Wrangler, Andreas Barth and Michael Henke\n"
            "for MHImdev and DSP3210mpeg.device.\n\n"
            "Program author: Darren Eveland\n"
            "Support: darrenhd@gmail.com\n"
            "Donations via PayPal to darrenhd@gmail.com",
            dspvis_active() ? "DSP3210" : "CPU", dec);
    es.es_StructSize = sizeof(es);
    es.es_Flags = 0;
    es.es_Title = (UBYTE *)"About AmiWave";
    es.es_TextFormat = (UBYTE *)"%s";
    es.es_GadgetFormat = (UBYTE *)"OK";
    EasyRequest(app.win, &es, NULL, AWT body);
}

static void play_pause(void);
static void next_track(int dir);
static void toggle_fav(void);
static void set_volume(int v);

static void menu_pick(UWORD code)
{
    while (code != MENUNULL && menustrip) {
        struct MenuItem *it = ItemAddress(menustrip, code);
        if (!it) break;
        switch ((ULONG)(aw_uptr)GTMENUITEM_USERDATA(it)) {
        case MI_ABOUT:      about(); break;
        case MI_PLAYLIST:   if (app.plwin) plwin_close(); else plwin_open(); break;
        case MI_RADIO:      radiowin_open(); break;
        case MI_ENVWIN:     envwin_open(); break;
        case MI_SNAPSHOT:   snapshot_windows(); break;
        case MI_ADDFILES:   plwin_open(); plwin_add_files(); break;
        case MI_QUIT:       quit = TRUE; break;
        case MI_PLAYPAUSE:  play_pause(); break;
        case MI_STOP:       app_stop(); break;
        case MI_NEXT:       next_track(1); break;
        case MI_PREV:       next_track(-1); break;
        case MI_FAV:        toggle_fav(); break;
        case MI_VOLUP:      set_volume(app.volume + 4); break;
        case MI_VOLDOWN:    set_volume(app.volume - 4); break;
        case MI_DEC_AUTO:   set_decoder(DEC_AUTO); break;
        case MI_DEC_68K:    set_decoder(DEC_68K); break;
        case MI_DEC_PPC:    set_decoder(DEC_PPC); break;
        case MI_DEC_ZZ9K:   set_decoder(DEC_ZZ9K); break;
        case MI_DEC_DSP:    set_decoder(DEC_DSP); break;
        case MI_DEC_MPEGA:  set_decoder(DEC_MPEGA); break;
        case MI_DEC_MHI:
            if (!app.ps.mhi_driver[0]) choose_mhi_driver();
            set_decoder(app.ps.mhi_driver[0] ? DEC_MHI : app.decoder);
            break;
        case MI_MHI_DRIVER: {
            char before[sizeof(app.ps.mhi_driver)];
            int was = app.decoder;
            aw_strlcpy(before, app.ps.mhi_driver, sizeof(before));
            if (choose_mhi_driver()) {
                set_decoder(DEC_MHI);
                /* already on MHI, but another driver: switch to it now */
                if (was == DEC_MHI && strcmp(before, app.ps.mhi_driver)) restart_current();
            }
            break;
        }
        case MI_DSPVIS:     set_dspvis((it->Flags & CHECKED) ? 1 : 0); break;
        case MI_MODE_SPECTRUM: case MI_MODE_MIRROR: case MI_MODE_SCOPE:
            set_mode((ULONG)(aw_uptr)GTMENUITEM_USERDATA(it) - MI_MODE_SPECTRUM); break;
        case MI_MODE_BB ... MI_MODE_LAST:
            set_mode((ULONG)(aw_uptr)GTMENUITEM_USERDATA(it) - MI_MODE_SPECTRUM); break;
        case MI_THEME_0: case MI_THEME_1: case MI_THEME_2: case MI_THEME_3:
            set_theme((ULONG)(aw_uptr)GTMENUITEM_USERDATA(it) - MI_THEME_0); break;
        case MI_WS_BORDERLESS:
        case MI_WS_STANDARD:
            {
                int ws = (ULONG)(aw_uptr)GTMENUITEM_USERDATA(it) == MI_WS_STANDARD ? WS_STANDARD : WS_BORDERLESS;
                if (ws != app.winstyle) {
                    app.winstyle = ws;
                    reopen_pending = TRUE;     /* done once the messages are handled */
                }
            }
            break;
        case MI_HQ: set_hq(1); break;
        case MI_HQ_OFF: set_hq(0); break;
        case MI_VIS_OFF: set_visoff(); break;
        case MI_FPS_25: set_slowfps(0); break;
        case MI_PPCGFX: set_ppcgfx((it->Flags & CHECKED) ? 1 : 0); break;
        case MI_ARMGFX:
            app.armgfx = (it->Flags & CHECKED) ? 1 : 0;
            arm_failed = FALSE;
            if (!app.armgfx && arm_gfx) arm_stop(NULL);
            arm_failed = FALSE;
            hq_force_full = 1;
            render();
            break;
        case MI_DIRECT: {
            const char *f = direct_format();
            app.direct = (it->Flags & CHECKED) ? 1 : 0;
            if (!app.direct) aw_strlcpy(dsp_note, "Screen: through the RTG system", sizeof(dsp_note));
            else if (f) { aw_strlcpy(dsp_note, "Screen: direct, ", sizeof(dsp_note)); strncat(dsp_note, f, sizeof(dsp_note) - 18); }
            else aw_strlcpy(dsp_note, "Screen: this format goes the old way", sizeof(dsp_note));
            decoder_note = 100;
            hq_force_full = 1;
            render();
            break;
        }
        case MI_EQ0 ... MI_EQ_LAST: {
            int k, p = (int)((ULONG)(aw_uptr)GTMENUITEM_USERDATA(it) - MI_EQ0);
            app.ps.mhi_eq = p;
            for (k = 0; k < 10; k++) app.ps.eq_band[k] = mhi_eq_preset[p][k];
            app.ps.eq_pre = 0;
            app.ps.eq_on = p != 0;
            app.ps.eq_seq++;
            aw_strlcpy(dsp_note, "Equaliser: ", sizeof(dsp_note));
            strncat(dsp_note, mhi_eq_name[p], sizeof(dsp_note) - 13);
            decoder_note = 60;
            sync_menus();
            render();
            break;
        }
        case MI_SKIN0 ... MI_SKIN_LAST: {
            int k = (int)((ULONG)(aw_uptr)GTMENUITEM_USERDATA(it) - MI_SKIN0);
            set_skin(k == 0 || k > nskins ? "" : skin_list[k - 1]);
            break;
        }
        case MI_SKINSMOOTH:
            skinwin_smooth = (it->Flags & CHECKED) ? 1 : 0;
            if (skin_mode) { hq_force_full = 1; render(); }
            break;
        case MI_SKINSZ1: case MI_SKINSZ15: case MI_SKINSZ2: {
            int h = 2 + (int)((ULONG)(aw_uptr)GTMENUITEM_USERDATA(it) - MI_SKINSZ1);
            if (h != app.skin_scale) {
                app.skin_scale = h;
                if (skin_mode) reopen_pending = TRUE;
            }
            break;
        }
        case MI_FIG0: case MI_FIG1: case MI_FIG2: case MI_FIG3: case MI_FIG4: case MI_FIG5: case MI_FIG10:
            fig_every = fig_choices[(ULONG)(aw_uptr)GTMENUITEM_USERDATA(it) - MI_FIG0];
            render();
            break;
        case MI_PAULA2AHI: {
            char err[64];
            paula2ahi = (it->Flags & CHECKED) ? 1 : 0;
            paula2ahi_failed = 0;
            if (!p2a_enable(paula2ahi, err, sizeof(err))) {
                paula2ahi = 0;
                aw_strlcpy(dsp_note, "Paula to AHI: ", sizeof(dsp_note));
                strncat(dsp_note, err, sizeof(dsp_note) - strlen(dsp_note) - 1);
            } else
                aw_strlcpy(dsp_note, paula2ahi ? "DSP3210mpeg's sound: through AHI (from the next track)"
                                               : "DSP3210mpeg's sound: through Paula", sizeof(dsp_note));
            if (!paula2ahi && hqual_set()) aw_strlcpy(dsp_note, HQUAL_NOTE, sizeof(dsp_note));
            decoder_note = 125;
            sync_menus();
            render();
            break;
        }
        case MI_PAULA:
            app.ps.paula = (it->Flags & CHECKED) ? 1 : 0;
            app.ps.paula_note[0] = 0;
            if (app.decoder != DEC_MHI) restart_current();      /* now, from where it is */
            aw_strlcpy(dsp_note, app.decoder == DEC_MHI ? "Not for MHI drivers: they play the sound themselves" :
                                 app.ps.paula ? "Sound straight to Paula: the Amiga's own sound sockets" : "Sound through AHI", sizeof(dsp_note));
            decoder_note = 125;
            render();
            break;
        case MI_DSPHALF:
            app.ps.dsp_half = (it->Flags & CHECKED) ? 1 : 0;
            if (app.decoder == DEC_DSP) restart_current();      /* now, from where it is */
            aw_strlcpy(dsp_note, app.ps.dsp_half ? "68k + DSP3210: half quality, 22 kHz"
                                                 : "68k + DSP3210: full quality", sizeof(dsp_note));
            decoder_note = 125;
            render();
            break;
        case MI_TITLEMOVE: title_move = (it->Flags & CHECKED) ? 1 : 0; render(); break;
        case MI_TIMINGS: app.timings = (it->Flags & CHECKED) ? 1 : 0; render(); break;
        case MI_LOGWIN:
            log_win = (it->Flags & CHECKED) ? 1 : 0;
            if (log_win && !logwin_open()) { log_win = 0; sync_menus(); }
            if (!log_win) logwin_close();
            break;
        case MI_NET8: case MI_NET16: case MI_NET32: case MI_NET64: case MI_NET128:
            /* used from the next connection on */
            src_rcvbuf_kb = 8 << ((ULONG)(aw_uptr)GTMENUITEM_USERDATA(it) - MI_NET8);
            aw_strlcpy(dsp_note, "Network window: from the next station on", sizeof(dsp_note));
            decoder_note = 75;
            break;
        case MI_FPS_12: set_slowfps(1);
            break;
        }
        if (reopen_pending) break;
        if (quit || !menustrip) break;
        code = it->NextSelect;
    }
}

/* Snapshot windows: AmiWave's place and size, and DSP Monitor's, ARM
   Monitor's, FPGA Temp Monitor's, the Fractals' and DSP Galaxy's if they are open on the same screen (in
   ENV: and ENVARC: AmiWave/DSPMonitor.win and so on, which they read when
   they start) */
static void save_prefs(void);
static WORD norm_w, norm_h;        /* (set further down) */
static void snapshot_windows(void)
{
    static const char *const title[8] = { "DSP Monitor", "ARM Monitor", "FPGA Temp Monitor", "DSP Fractal", "ARM Fractal", "68k Fractal",
                                           "PPC Fractal", "DSP Galaxy" };
    static const char *const var[8] = { "AmiWave/DSPMonitor.win", "AmiWave/ARMMonitor.win", "AmiWave/FPGATempMonitor.win",
                                         "AmiWave/DSPFractal.win", "AmiWave/ARMFractal.win", "AmiWave/Fractal68k.win",
                                         "AmiWave/PPCFractal.win", "AmiWave/DSPGalaxy.win" };
    char got[80];
    int k;
    if (!app.win) return;
    snap_x = app.win->LeftEdge;
    snap_y = app.win->TopEdge;
    snap_w = skin_mode ? norm_w : CW;
    snap_h = skin_mode ? norm_h : CH;
    save_prefs();
    aw_strlcpy(got, "Snapshot: AmiWave", sizeof(got));
    for (k = 0; k < 8; k++) {
        struct Window *w;
        char v[48];
        ULONG lock = LockIBase(0);
        v[0] = 0;
        for (w = app.scr->FirstWindow; w; w = w->NextWindow)
            if (w->Title && strncmp((const char *)w->Title, title[k], strlen(title[k])) == 0) {     /* (DSP Fractal's says more) */
                sprintf(v, "%d %d %d %d", w->LeftEdge, w->TopEdge, w->Width, w->Height);
                break;
            }
        UnlockIBase(lock);
        if (v[0] && SetVar((STRPTR)var[k], (STRPTR)v, strlen(v), GVF_GLOBAL_ONLY | GVF_SAVE_VAR)) {
            strncat(got, ", ", sizeof(got) - strlen(got) - 1);
            strncat(got, title[k], sizeof(got) - strlen(got) - 1);
        }
    }
    {
        char v[48];
        if (logwin_box(v) && SetVar((STRPTR)"AmiWave/LogWindow.win", (STRPTR)v, strlen(v), GVF_GLOBAL_ONLY | GVF_SAVE_VAR))
            strncat(got, ", log", sizeof(got) - strlen(got) - 1);
    }
    aw_strlcpy(dsp_note, got, sizeof(dsp_note));
    decoder_note = 100;
    render();
}

static void press(int b)
{
    switch (b) {
    case B_CLOSE: quit = TRUE; break;
    case B_PREV:  next_track(-1); break;
    case B_PLAY:  play_pause(); break;
    case B_NEXT:  next_track(1); break;
    case B_STAR:  toggle_fav(); break;
    case B_MODE:  set_mode(app.mode + 1); break;
    case B_THEME: set_theme(app.theme + 1); break;
    case B_LIST:
        if (app.plwin) plwin_close();
        else plwin_open();
        break;
    case B_SHUF:
        app.shuffle = !app.shuffle;
        aw_strlcpy(dsp_note, app.shuffle ? "Shuffle on" : "Shuffle off", sizeof(dsp_note));
        decoder_note = 75;
        render();
        break;
    case B_REP:
        app.repeat = !app.repeat;
        aw_strlcpy(dsp_note, app.repeat ? "Repeat on: the playlist starts again at its end" : "Repeat off: playing stops at the end of the playlist", sizeof(dsp_note));
        decoder_note = 75;
        render();
        break;
    }
}

/* ------------------------------------------------------------------ */
/* Winamp 2.x skins                                                     */
/* ------------------------------------------------------------------ */
/* A skin replaces the whole main window: the player, and below it the
   equaliser and the playlist when they are shown. It needs the smooth
   (RTG) drawing; skinwin.c does the picture, this part the clicks. */

static struct Skin skin_cur;
static int skin_loaded;
static struct SkinWin skw;
static int sk_btn, sk_drag, sk_remaining, sk_top, sk_sel = -1, sk_dc_row = -1;
static ULONG sk_dc_s, sk_dc_m;
static char sk_note[64];
static ULONG sk_note_until;
static WORD norm_w = 480, norm_h = 250;     /* the window without a skin */

static int ci_cmp(const char *a, const char *b)
{
    for (;; a++, b++) {
        int x = (unsigned char)*a, y = (unsigned char)*b;
        if (x >= 'A' && x <= 'Z') x += 32;
        if (y >= 'A' && y <= 'Z') y += 32;
        if (x != y || !x) return x - y;
    }
}

/* the skins in PROGDIR:skins: .wsz / .zip files and unpacked drawers */
static void skin_found(const char *n, int dir)
{
    LONG l = strlen(n);
    if (nskins >= MAX_SKINS || l >= (LONG)sizeof(skin_list[0]) || n[0] == '.') return;
    if (dir || (l > 4 && (!ci_cmp(n + l - 4, ".wsz") || !ci_cmp(n + l - 4, ".zip"))))
        strcpy(skin_list[nskins++], n);
}

static void skin_scan(void)
{
    int i, j;
    nskins = 0;
#ifdef __amigaos4__
    {
        APTR ctx = ObtainDirContextTags(EX_StringNameInput, (CONST_STRPTR)"PROGDIR:skins",
                                        EX_DataFields, EXF_NAME | EXF_TYPE, TAG_END);
        struct ExamineData *d;
        if (!ctx) return;
        while ((d = ExamineDir(ctx)) != NULL) skin_found((const char *)d->Name, EXD_IS_DIRECTORY(d));
        ReleaseDirContext(ctx);
    }
#else
    {
        BPTR lock = Lock((STRPTR)"PROGDIR:skins", ACCESS_READ);
        struct FileInfoBlock *fib;
        if (!lock) return;
        fib = AllocDosObject(DOS_FIB, NULL);
        if (fib && Examine(lock, fib))
            while (ExNext(lock, fib)) skin_found((const char *)fib->fib_FileName, fib->fib_DirEntryType > 0);
        if (fib) FreeDosObject(DOS_FIB, fib);
        UnLock(lock);
    }
#endif
    for (i = 1; i < nskins; i++)            /* in order of name */
        for (j = i; j > 0 && ci_cmp(skin_list[j - 1], skin_list[j]) > 0; j--) {
            char t[48];
            strcpy(t, skin_list[j]); strcpy(skin_list[j], skin_list[j - 1]); strcpy(skin_list[j - 1], t);
        }
}

/* a skin's name without .wsz, for the menu */
static void skin_title(char *out, const char *n, int size)
{
    LONG l;
    aw_strlcpy(out, n, size);
    l = strlen(out);
    if (l > 4 && (!ci_cmp(out + l - 4, ".wsz") || !ci_cmp(out + l - 4, ".zip"))) out[l - 4] = 0;
}

static unsigned char *read_whole(const char *path, long *len)
{
    BPTR fh = Open((STRPTR)path, MODE_OLDFILE);
    unsigned char *b = NULL;
    LONG n;
    if (!fh) return NULL;
#ifdef __amigaos4__
    n = (LONG)GetFileSize(fh);
#else
    Seek(fh, 0, OFFSET_END);
    n = Seek(fh, 0, OFFSET_BEGINNING);
#endif
    if (n > 0 && n < 8L * 1024 * 1024 && (b = malloc(n)) != NULL) {
        if (Read(fh, b, n) != n) { free(b); b = NULL; }
        else *len = n;
    }
    Close(fh);
    return b;
}

static unsigned char *skin_dir_read(void *ctx, const char *name, long *len)
{
    char path[400];
    aw_strlcpy(path, (const char *)ctx, sizeof(path));
    AddPart((STRPTR)path, (STRPTR)name, sizeof(path));
    return read_whole(path, len);
}

static BOOL skin_load_named(struct Skin *s, const char *name, const struct Skin *base)
{
    char path[400];
    long len = 0;
    unsigned char *b;
    BOOL ok;
    strcpy(path, "PROGDIR:skins");
    AddPart((STRPTR)path, (STRPTR)name, sizeof(path));
    b = read_whole(path, &len);
    if (b) {                        /* a .wsz file */
        ok = skin_load_zip(s, b, len, base);
        free(b);
        return ok;
    }
    return skin_load_dir(s, skin_dir_read, path, base);    /* a drawer */
}

/* loads app.skin; what a skin leaves out comes from Modern */
static void skin_apply(void)
{
    skw.skin = NULL;
    if (skin_loaded) { skin_free(&skin_cur); skin_loaded = 0; }
    if (!app.skin[0]) return;
    if (!skin_load_named(&skin_cur, app.skin, NULL)) {
        aw_strlcpy(dsp_note, "Can't read the skin ", sizeof(dsp_note));
        strncat(dsp_note, app.skin, sizeof(dsp_note) - 21);
        decoder_note = 125;
        app.skin[0] = 0;
        return;
    }
    if (skin_cur.loaded < SKS_N) {
        struct Skin base;
        if (skin_load_named(&base, "Modern.wsz", NULL)) {
            skin_free(&skin_cur);
            if (!skin_load_named(&skin_cur, app.skin, &base)) { skin_free(&base); app.skin[0] = 0; return; }
            skin_free(&base);
        }
    }
    skin_loaded = 1;
}

static void set_skin(const char *name)
{
    if (!strcmp(name, app.skin) && (skin_loaded || !name[0])) return;
    skw.skin = NULL;                /* nothing draws with the old one now */
    aw_strlcpy(app.skin, name, sizeof(app.skin));
    skin_apply();
    if (app.skin[0] && !skin_wanted()) {
        aw_strlcpy(dsp_note, "Skins need a true colour (RTG) screen", sizeof(dsp_note));
        decoder_note = 150;
    }
    reopen_pending = TRUE;
}

static BOOL screen_rtg(void)
{
    struct BitMap *bm;
    if (!CyberGfxBase || !app.scr) return FALSE;
    bm = app.scr->RastPort.BitMap;
    return GetCyberMapAttr(bm, CYBRMATTR_ISCYBERGFX) && GetCyberMapAttr(bm, CYBRMATTR_DEPTH) > 8;
}

/* a skin should be shown: one is chosen and the screen can show it */
static BOOL skin_wanted(void)
{
    /* a skin needs a true colour screen, not the Graphics setting: that
       one is for AmiWave's own look (the skin is drawn the smooth way) */
    return app.skin[0] && skin_loaded && screen_rtg();
}

static int skin_h(void) { return skinwin_height(app.skin_eq, app.skin_pl); }

static const char *sk_pl_name(void *ctx, int i)
{
    struct PlItem *it = pl_get(&app.pl, i);
    (void)ctx;
    return it ? it->name : "";
}

static void skin_note(const char *s)
{
    aw_strlcpy(sk_note, s, sizeof(sk_note));
    sk_note_until = tick_count + 50;
}

/* the status line under the skin: which decoder plays, and its figures
   (what the AmiWave look shows under its buttons at the top right) */
static const char *skin_status(void)
{
    static char line[160];
    static const char *pref[NDECODERS] = { "Auto", "68k", "PowerPC", "MHI", "ZZ9000 card", "68k + DSP3210", "mpega.library" };
    const char *t, *a;
    char status[320], *p;
    build_texts(&t, &a, status, 1);
    if (decoder_note > 0 && dsp_note[0]) {
        aw_strlcpy(line, dsp_note, sizeof(line));
        return line;
    }
    if (disp_state == PS_PLAYING || disp_state == PS_PAUSED) {
        aw_strlcpy(line, disp_decoder[0] ? disp_decoder : "-", 40);
        for (p = perf; *p && strlen(line) < sizeof(line) - 4; p++) {
            /* the figures, one after another */
            if (p == perf || *p == '\n') strcat(line, "  ");
            if (*p != '\n') { LONG n = strlen(line); line[n] = *p; line[n + 1] = 0; }
        }
    } else if (disp_state == PS_CONNECTING || disp_state == PS_BUFFERING) {
        strcpy(line, disp_state == PS_CONNECTING ? "Connecting..." : "Buffering...");
    } else {
        strcpy(line, "Stopped   decoder: ");
        strcat(line, app.decoder >= 0 && app.decoder < NDECODERS ? pref[app.decoder] : "-");
        if (app.decoder == DEC_MHI && app.ps.mhi_driver[0]) {
            strcat(line, " ");
            strncat(line, FilePart((STRPTR)app.ps.mhi_driver), 40);
        }
    }
    return line;
}

static void skin_state(struct SkinState *st)
{
    static char title[AW_STR * 2 + 40];
    static int bars[19], peaks[19], scope[76];
    int i, rows = skinwin_pl_rows(&skw);
    memset(st, 0, sizeof(*st));
    st->state = disp_state == PS_PAUSED ? 2 :
                (disp_state == PS_PLAYING || disp_state == PS_BUFFERING || disp_state == PS_CONNECTING) ? 1 : 0;
    st->elapsed = (long)disp_elapsed;
    st->total = disp_stream ? 0 : (long)disp_duration;
    st->remaining = sk_remaining;
    if (sk_note[0] && (LONG)(sk_note_until - tick_count) > 0) st->title = sk_note;
    else {
        /* "3. Artist - Title (4:05)", as Winamp writes it */
        char *p = title;
        sk_note[0] = 0;
        if (app.cur >= 0) { sprintf(p, "%ld. ", (long)app.cur + 1); p += strlen(p); }
        if (disp_artist[0] && !strstr(disp_title, disp_artist)) { strcpy(p, disp_artist); strcat(p, " - "); p += strlen(p); }
        strcpy(p, disp_title[0] ? disp_title : "AmiWave " AW_VERSION);
        if (st->total) {
            p += strlen(p);
            sprintf(p, " (%ld:%02ld)", st->total / 60, st->total % 60);
        }
        if (disp_state == PS_ERROR && disp_msg[0]) aw_strlcpy(title, disp_msg, sizeof(title));
        st->title = title;
    }
    st->kbps = (int)disp_bitrate;
    st->khz = (int)((disp_rate + 500) / 1000);
    st->stereo = st->state ? 1 : -1;
    st->volume = app.volume * 100 / 64;
    st->balance = 0;
    if (!disp_stream && disp_seekable && disp_duration)
        st->pos = (seeking || seek_show > 0) ? seek_pm : (int)(disp_elapsed * 1000 / disp_duration);
    else
        st->pos = -1;
    if (st->pos > 1000) st->pos = 1000;
    st->shuffle = app.shuffle;
    st->repeat = app.repeat;
    st->show_eq = app.skin_eq;
    st->show_pl = app.skin_pl;
    st->eq_on = app.ps.eq_on;
    st->eq_auto = 0;
    for (i = 0; i < 10; i++) st->eq[i] = app.ps.eq_band[i];
    st->pre = app.ps.eq_pre;
    st->vis_mode = app.visoff ? 2 : sk_vis;
    st->viz = &viz;
    st->wave = vis_window;
    st->vis_frame = tick_count;
    for (i = 0; i < 19; i++) {
        /* 32 bands of 64 rows: to 19 bars of 16 */
        int b = i * VIZ_BANDS / 19;
        long l = vis.level[b] >> 10, k = vis.peak[b] >> 10;
        bars[i] = l < 0 ? 0 : l > 16 ? 16 : (int)l;
        peaks[i] = k < 0 ? 0 : k > 16 ? 16 : (int)k;
    }
    for (i = 0; i < 76; i++) {
        long v = vis_window[i * VIS_SAMPLES / 76] / 2048;
        scope[i] = v < -8 ? -8 : v > 7 ? 7 : (int)v;
    }
    st->bars = bars;
    st->peaks = peaks;
    st->scope = scope;
    st->blink = disp_state != PS_PAUSED || (tick_count / 12) % 2 == 0;
    st->active = (app.win->Flags & WFLG_WINDOWACTIVE) != 0;
    if (sk_top > app.pl.count - rows) sk_top = app.pl.count - rows;
    if (sk_top < 0) sk_top = 0;
    if (sk_sel >= app.pl.count) sk_sel = app.pl.count - 1;
    st->pl_count = (int)app.pl.count;
    st->pl_cur = (int)app.cur;
    st->pl_sel = sk_sel;
    st->pl_top = sk_top;
    st->pl_name = sk_pl_name;
    st->pl_len = NULL;
    st->pl_total = -1;
    st->marquee_t = tick_count;
    st->status = skin_status();
}

static void send_rects(struct HQRect *r, int n);

static void render_skin(void)
{
    struct SkinState st;
    struct SkinRect r[SKW_MAX_RECTS];
    struct HQRect hr[SKW_MAX_RECTS];
    LONG need = (LONG)lay.w * lay.h * 4;
    int n, i, m = 0;
    ULONG t0;
    ppc_collect();
    arm_collect();
    if (need > hq_fb_size) {
        if (hq_fb) FreeVec(hq_fb);
        hq_fb = AllocVec(need, MEMF_ANY);
        hq_fb_size = hq_fb ? need : 0;
        if (!hq_fb) return;
        hq_force_full = 1;
    }
    t0 = eclock();
    skin_state(&st);
    n = skinwin_draw(&skw, &st, hq_fb, lay.w, lay.h, r, hq_force_full);
    hq_force_full = 0;
    for (i = 0; i < n; i++) {
        WORD x = r[i].x, y = r[i].y, w = r[i].w, h = r[i].h;
        if (x + w > lay.w) w = lay.w - x;
        if (y + h > lay.h) h = lay.h - y;
        if (w <= 0 || h <= 0) continue;
        hr[m].x = x; hr[m].y = y; hr[m].w = w; hr[m].h = h;
        m++;
    }
    t_acc_draw += eclock() - t0;
    t0 = eclock();
    if (m) send_rects(hr, m);
    t_acc_copy += eclock() - t0;
    t_frames++;
}

/* the window's size follows what the skin shows */
static void skin_resize(void)
{
    WORD w = SKW_SIZE(SKW_W, app.skin_scale), h = SKW_SIZE(skin_h(), app.skin_scale), t = app.win->TopEdge;
    if (t + h > app.scr->Height) t = app.scr->Height - h;
    if (t < 0) t = 0;
    if (h > app.scr->Height) h = app.scr->Height;
    ChangeWindowBox(app.win, app.win->LeftEdge, t, w, h);
}

static void eq_changed(void)
{
    app.ps.eq_seq++;
    render();
}

static int random_track(void)
{
    static ULONG seed = 0x1234567UL;
    LONG n = app.pl.count, k;
    if (n <= 1) return 0;
    seed = seed * 1103515245UL + 12345UL + tick_count;
    k = (LONG)((seed >> 8) % (ULONG)(n - 1));
    return (int)(k >= app.cur ? k + 1 : k);
}

static void skin_add_files(int play)
{
    LONG before = app.pl.count;
    plwin_add_files();
    if (play && app.pl.count > before) app_play(before);
    render();
}

static void skin_action(int h)
{
    switch (h) {
    case SKH_CLOSE: quit = TRUE; break;
    case SKH_MINIMIZE: WindowToBack(app.win); break;
    case SKH_OPTIONS: case SKH_ABOUT: about(); break;
    case SKH_SHADE:
        app.skin_eq = app.skin_pl = 0;
        skin_resize();
        break;
    case SKH_PREV: case SKH_PL_PREV: next_track(-1); break;
    case SKH_NEXT: case SKH_PL_NEXT: next_track(1); break;
    case SKH_PLAY: case SKH_PL_PLAY:
        if (disp_state == PS_PAUSED) player_command(&app.ps, PC_RESUME, NULL);
        else if (sk_sel >= 0 && sk_sel != app.cur && app.skin_pl) app_play(sk_sel);
        else app_play(app.cur < 0 ? 0 : app.cur);
        break;
    case SKH_PAUSE: case SKH_PL_PAUSE:
        if (disp_state == PS_PLAYING || disp_state == PS_PAUSED) play_pause();
        break;
    case SKH_STOP: case SKH_PL_STOP: app_stop(); break;
    case SKH_EJECT: case SKH_PL_EJECT: skin_add_files(1); break;
    case SKH_SHUFFLE: app.shuffle = !app.shuffle; skin_note(app.shuffle ? "Shuffle on" : "Shuffle off"); break;
    case SKH_REPEAT: app.repeat = !app.repeat; skin_note(app.repeat ? "Repeat on" : "Repeat off"); break;
    case SKH_EQBTN: app.skin_eq = !app.skin_eq; skin_resize(); break;
    case SKH_PLBTN: app.skin_pl = !app.skin_pl; skin_resize(); break;
    case SKH_EQ_CLOSE: app.skin_eq = 0; skin_resize(); break;
    case SKH_PL_CLOSE: app.skin_pl = 0; skin_resize(); break;
    case SKH_EQ_ON:
        app.ps.eq_on = !app.ps.eq_on;
        skin_note(app.ps.eq_on ? "Equaliser on" : "Equaliser off");
        eq_changed();
        break;
    case SKH_EQ_AUTO: skin_note("EQ: use Presets to step through"); break;
    case SKH_EQ_PRESETS: {
        int k, p = (app.ps.mhi_eq + 1) % NEQ;
        char t[64];
        app.ps.mhi_eq = p;
        for (k = 0; k < 10; k++) app.ps.eq_band[k] = mhi_eq_preset[p][k];
        app.ps.eq_pre = 0;
        app.ps.eq_on = 1;
        strcpy(t, "EQ preset: ");
        strncat(t, mhi_eq_name[p], sizeof(t) - 12);
        skin_note(t);
        sync_menus();
        eq_changed();
        break;
    }
    case SKH_PL_ADD: skin_add_files(0); break;
    case SKH_PL_REM:
        if (sk_sel >= 0 && sk_sel < app.pl.count) {
            plwin_remove(sk_sel);
            pl_save(&app.pl, PLAYLIST_FILE);
        }
        break;
    case SKH_PL_SEL: sk_sel = (int)app.cur; break;
    case SKH_PL_MISC: radiowin_open(); break;
    case SKH_PL_LISTBTN: if (app.plwin) plwin_close(); else plwin_open(); break;
    }
    render();
}

/* a slider follows the mouse */
static void skin_slide(int what, WORD x, WORD y)
{
    struct SkinState st;
    int v;
    skin_state(&st);
    v = skinwin_value(&skw, &st, what, x, y);
    if (what == SKH_VOLUME) set_volume((v * 64 + 500) / 1000);
    else if (what == SKH_POS) { seek_pm = v; render(); }
    else if (what == SKH_PL_SCROLL) { sk_top = v; render(); }
    else if (what == SKH_EQ_PRE) { if (app.ps.eq_pre != v) { app.ps.eq_pre = (signed char)v; eq_changed(); } }
    else if (what >= SKH_EQ_BAND0 && what < SKH_EQ_BAND0 + 10) {
        int b = what - SKH_EQ_BAND0;
        if (app.ps.eq_band[b] != v) { app.ps.eq_band[b] = (signed char)v; eq_changed(); }
    }
}

static void skin_down(WORD x, WORD y, ULONG secs, ULONG micros, UWORD qual)
{
    struct SkinState st;
    int h;
    skin_state(&st);
    h = skinwin_hit(&skw, &st, x, y);
    switch (h) {
    case SKH_NONE: break;
    case SKH_DRAG:
        dragging = 1;
        break;
    case SKH_TIME: sk_remaining = !sk_remaining; render(); break;
    case SKH_VIS: {
        /* analyser, scope, AmiWave's 18 styles, off; with Shift backwards */
        static const char *const own[3] = { "Visualiser: analyser", "Visualiser: scope", "Visualiser: off" };
        int last = SKV_STYLE + VIZ_STYLES - 2, back = (qual & (IEQUALIFIER_LSHIFT | IEQUALIFIER_RSHIFT)) != 0;
        /* the menu's "off" is the skin's off too: a click from there turns
           the visualiser on and goes round them all, back to off */
        int cur = app.visoff ? 2 : sk_vis;
        if (!back) sk_vis = cur == 1 ? SKV_STYLE : cur == last ? 2 : cur == 2 ? 0 : cur + 1;
        else sk_vis = cur == SKV_STYLE ? 1 : cur == 0 ? 2 : cur == 2 ? last : cur - 1;
        if ((sk_vis == 2) != (app.visoff != 0)) {
            app.visoff = sk_vis == 2;
            hq_force_full = 1;
            sync_menus();
        }
        if (sk_vis >= SKV_STYLE) {
            char t[64];
            strcpy(t, "Visualiser: ");
            strcat(t, viz_style_names[sk_vis - SKV_STYLE + 1]);
            skin_note(t);
        } else
            skin_note(own[sk_vis]);
        render();
        break;
    }
    case SKH_BALANCE: break;           /* AmiWave plays both channels as they are */
    case SKH_PL_LIST: {
        int row = skinwin_value(&skw, &st, SKH_PL_LIST, x, y);
        if (row >= 0) {
            if (row == sk_dc_row && DoubleClick(sk_dc_s, sk_dc_m, secs, micros)) { app_play(row); sk_dc_row = -1; }
            else { sk_dc_row = row; sk_dc_s = secs; sk_dc_m = micros; }
            sk_sel = row;
        }
        render();
        break;
    }
    case SKH_VOLUME: case SKH_POS: case SKH_PL_SCROLL: case SKH_EQ_PRE:
        if (h == SKH_POS) seeking = 1;
        sk_drag = h;
        skw.pressed = h;
        skin_slide(h, x, y);
        render();
        break;
    default:
        if (h >= SKH_EQ_BAND0 && h < SKH_EQ_BAND0 + 10) {
            sk_drag = h;
            skw.pressed = h;
            skin_slide(h, x, y);
            render();
        } else {
            sk_btn = h;
            skw.pressed = h;
            render();
        }
        break;
    }
    drag_mx = app.scr->MouseX;
    drag_my = app.scr->MouseY;
    drag_wx = app.win->LeftEdge;
    drag_wy = app.win->TopEdge;
    drag_ww = app.win->Width;
    drag_wh = app.win->Height;
}

static void skin_up(WORD x, WORD y)
{
    struct SkinState st;
    if (sk_drag == SKH_POS) {
        seeking = 0;
        seek_show = 25;
        app.ps.cmd_seek = seek_pm;
        player_command(&app.ps, PC_SEEK, NULL);
    }
    if (sk_btn) {
        int b = sk_btn;
        skin_state(&st);
        sk_btn = 0;
        skw.pressed = 0;
        if (skinwin_hit(&skw, &st, x, y) == b) skin_action(b);
    }
    sk_drag = 0;
    skw.pressed = 0;
    dragging = 0;
    render();
}

static void skin_move(WORD x, WORD y)
{
    if (sk_drag) skin_slide(sk_drag, x, y);
    else if (sk_btn) {
        struct SkinState st;
        int p;
        skin_state(&st);
        p = skinwin_hit(&skw, &st, x, y) == sk_btn ? sk_btn : 0;
        if (p != skw.pressed) { skw.pressed = p; render(); }
    }
}

/* the mouse wheel: over the playlist it scrolls, elsewhere the volume */
static BOOL skin_wheel(int dir)
{
    WORD y = app.win->MouseY * 2 / app.skin_scale;
    WORD y0 = SKW_MAINH + (app.skin_eq ? SKW_EQH : 0);
    if (app.skin_pl && y >= y0 && y < y0 + SKW_PLH) {
        sk_top += dir * 3;
        render();
        return TRUE;
    }
    return FALSE;
}

/* coming back to the window: look in the skins drawer again, and if what
   is there changed, build the menus again so the Winamp skin menu lists it */
static void skins_recheck(void)
{
    char before[MAX_SKINS][48];
    int n = nskins;
    memcpy(before, skin_list, sizeof(before));
    skin_scan();
    if (n == nskins && !memcmp(before, skin_list, (size_t)n * sizeof(before[0]))) return;
    free_menus();
    setup_menus();
}

static void handle_window(void)
{
    struct IntuiMessage *im;
    BOOL moved = FALSE, sized = FALSE;
    WORD mx = 0, my = 0;

    while (!reopen_pending && (im = (struct IntuiMessage *)GetMsg(app.win->UserPort)) != NULL) {
        ULONG cls = im->Class;
        UWORD code = im->Code;
        UWORD imsg_qual = im->Qualifier;
        ULONG isecs = im->Seconds, imicros = im->Micros;
        WORD x = im->MouseX - CX0, y = im->MouseY - CY0;
        ReplyMsg((struct Message *)im);

        switch (cls) {
        case IDCMP_CLOSEWINDOW:
            dbg("close gadget");
            quit = TRUE;
            break;
        case IDCMP_MENUPICK:
            menu_pick(code);
            break;
        case IDCMP_ACTIVEWINDOW:
            skins_recheck();    /* a skin copied into the drawer meanwhile shows up */
            break;
        case IDCMP_NEWSIZE:
            hq_force_full = 1;
            if (alloc_offscreen()) {
                do_layout();
                if (skin_mode) skinwin_setup(&skw, &skin_cur, app.skin_scale, app.skin_eq, app.skin_pl);
                render();
            }
            break;
        case IDCMP_REFRESHWINDOW:
            hq_force_full = 1;
            BeginRefresh(app.win);
            EndRefresh(app.win, TRUE);
            render();
            break;
        case IDCMP_MOUSEBUTTONS:
            if (skin_mode) {
                if (code == SELECTDOWN) skin_down(x, y, isecs, imicros, imsg_qual);
                else if (code == SELECTUP) skin_up(x, y);
                break;
            }
            if (code == SELECTDOWN) {
                int b = hit(x, y), vh = b < 0 ? volume_hit(x, y) : 0;
                if (vh == 1) {
                    vol_drag = 1;
                    set_volume(volume_at(x));
                } else if (vh == 2) {
                    /* the speaker mutes, and a second click brings the volume back */
                    if (app.volume) { vol_before_mute = app.volume; set_volume(0); }
                    else set_volume(vol_before_mute ? vol_before_mute : 48);
                } else if (b < 0 && progress_hit(x, y)) {
                    seeking = 1;
                    seek_pm = progress_at(x);
                    render();
                } else if (b >= 0) {
                    pressed = hover_press = b;
                } else if (x >= lay.vx && x < lay.vx + lay.vw && y >= lay.vy && y < lay.vy + lay.vh) {
                    /* click the visualiser: next style (with Shift: the previous one) */
                    set_mode(app.mode + ((imsg_qual & (IEQUALIFIER_LSHIFT | IEQUALIFIER_RSHIFT)) ? -1 : 1));
                } else if (x >= lay.size_x && y >= lay.size_y) {
                    resizing = 1;
                } else if (app.winstyle == WS_BORDERLESS) {
                    dragging = 1;
                }
                drag_mx = app.scr->MouseX;
                drag_my = app.scr->MouseY;
                drag_wx = app.win->LeftEdge;
                drag_wy = app.win->TopEdge;
                drag_ww = app.win->Width;
                drag_wh = app.win->Height;
            } else if (code == SELECTUP) {
                vol_drag = 0;
                if (seeking) {
                    seeking = 0;
                    seek_pm = progress_at(x);
                    seek_show = 25;            /* until the player has caught up */
                    app.ps.cmd_seek = seek_pm;
                    player_command(&app.ps, PC_SEEK, NULL);
                    render();
                }
                if (pressed >= 0 && hit(x, y) == pressed) press(pressed);
                pressed = hover_press = -1;
                dragging = resizing = 0;
            }
            break;
        case IDCMP_MOUSEMOVE:
            mx = app.scr->MouseX;
            my = app.scr->MouseY;
            if (dragging) moved = TRUE;
            if (skin_mode) { skin_move(x, y); break; }
            if (resizing) sized = TRUE;
            if (pressed >= 0) hover_press = hit(x, y);
            if (seeking) { seek_pm = progress_at(x); render(); }
            if (vol_drag) set_volume(volume_at(x));
            break;
        case IDCMP_VANILLAKEY:
            switch (code) {
            case 27: quit = TRUE; break;
            case ' ': play_pause(); break;
            case 'n': case 'N': next_track(1); break;
            case 'b': case 'B': next_track(-1); break;
            case 's': case 'S': app_stop(); break;
            case 'p': case 'P': case 'l': case 'L': press(B_LIST); break;
            case 'r': case 'R': radiowin_open(); break;
            case 'm': case 'M': press(B_MODE); break;
            case 't': case 'T': press(B_THEME); break;
            case 'f': case 'F': toggle_fav(); break;
            case 'v': case 'V': set_dspvis(!app.dspvis); break;
            case 'g': case 'G': set_hq(!app.hq); break;
            case 'i': case 'I': app.timings = !app.timings; sync_menus(); render(); break;
            case 'd': case 'D': set_decoder((app.decoder + 1) % NDECODERS); break;
            case '+': case '=': set_volume(app.volume + 4); break;
            case '-': set_volume(app.volume - 4); break;
            }
            break;
        case IDCMP_RAWKEY:
            switch (code) {
            case 0x4C: set_volume(app.volume + 4); break;   /* up */
            case 0x4D: set_volume(app.volume - 4); break;   /* down */
            case 0x4E: next_track(1); break;                /* right */
            case 0x4F: next_track(-1); break;               /* left */
            case 0x7A: if (!skin_mode || !skin_wheel(-1)) set_volume(app.volume + 2); break;   /* mouse wheel (NewMouse) */
            case 0x7B: if (!skin_mode || !skin_wheel(1)) set_volume(app.volume - 2); break;
            }
            break;
        }
    }

    if (moved) {
        WORD tx = drag_wx + (mx - drag_mx), ty = drag_wy + (my - drag_my);
        if (tx < 0) tx = 0;
        if (ty < 0) ty = 0;
        if (tx + app.win->Width > app.scr->Width) tx = app.scr->Width - app.win->Width;
        if (ty + app.win->Height > app.scr->Height) ty = app.scr->Height - app.win->Height;
        ChangeWindowBox(app.win, tx, ty, app.win->Width, app.win->Height);
    }
    if (sized) {
        WORD tw = drag_ww + (mx - drag_mx), th = drag_wh + (my - drag_my);
        if (tw < app.win->MinWidth) tw = app.win->MinWidth;
        if (th < app.win->MinHeight) th = app.win->MinHeight;
        if (app.win->LeftEdge + tw > app.scr->Width) tw = app.scr->Width - app.win->LeftEdge;
        if (app.win->TopEdge + th > app.scr->Height) th = app.scr->Height - app.win->TopEdge;
        if (tw != app.win->Width || th != app.win->Height)
            ChangeWindowBox(app.win, app.win->LeftEdge, app.win->TopEdge, tw, th);
    }
}

/* ------------------------------------------------------------------ */
/* settings                                                             */
/* ------------------------------------------------------------------ */

static WORD pref_x = -1, pref_y = -1, pref_w = 480, pref_h = 250;

static BOOL prefs_move;         /* read from the old place: to be saved in the new one */

static void load_prefs(void)
{
    struct Process *me = (struct Process *)FindTask(NULL);
    APTR old = me->pr_WindowPtr;
    BPTR fh;
    char line[320];
    me->pr_WindowPtr = (APTR)-1;
    fh = Open((STRPTR)PREFS_FILE, MODE_OLDFILE);
    if (!fh) fh = Open((STRPTR)(PREFS_FILE ".new"), MODE_OLDFILE);
    me->pr_WindowPtr = old;
    if (!fh) {
        fh = Open((STRPTR)OLD_PREFS_FILE, MODE_OLDFILE);            /* where it was before 1.4 */
        prefs_move = fh != 0;
    }
    if (!fh) return;
    if (FGets(fh, (STRPTR)line, sizeof(line))) {
        int t = 0, m = 0, v = 64, x = -1, y = -1, w = 480, h = 250, dec = 0, dv = 1, ws = 0, hq = 1, vo = 0, sf = 0, ti = 0, pg = 1, eq = 0, di = 1, ag = 1;
        if (sscanf(line, "%d %d %d %d %d %d %d %d %d %d %d %d %d %d %d %d %d %d", &t, &m, &v, &x, &y, &w, &h, &dec, &dv, &ws, &hq, &vo, &sf, &ti, &pg, &eq, &di, &ag) >= 3) {
            app.armgfx = ag ? 1 : 0;
            app.direct = di ? 1 : 0;
            app.ps.mhi_eq = (eq >= 0 && eq < NEQ) ? eq : 0;
            app.ppcgfx = pg ? 1 : 0;
            app.timings = ti ? 1 : 0;
            app.visoff = vo ? 1 : 0;
            app.slowfps = sf ? 1 : 0;
            app.dspvis = dv ? 1 : 0;
            app.winstyle = ws ? WS_STANDARD : WS_BORDERLESS;
            app.hq = hq ? 1 : 0;
            if (dec >= 0 && dec < NDECODERS) app.decoder = dec;
            if (t >= 0 && t < NTHEMES) app.theme = t;
            if (m >= 0 && m < NMODES) app.mode = m;
            if (v >= 0 && v <= 64) app.volume = v;
            pref_x = x; pref_y = y;
            if (w >= 280 && h >= 130) { pref_w = w; pref_h = h; }
        }
    }
    {   /* the equaliser follows the preset, unless the file says more */
        int k;
        for (k = 0; k < 10; k++) app.ps.eq_band[k] = mhi_eq_preset[app.ps.mhi_eq][k];
        app.ps.eq_on = app.ps.mhi_eq != 0;
    }
    while (FGets(fh, (STRPTR)line, sizeof(line))) {
        LONG n = strlen(line);
        while (n > 0 && (line[n - 1] == '\n' || line[n - 1] == '\r')) line[--n] = 0;
        if (strncmp(line, "mhi=", 4) == 0) aw_strlcpy(app.ps.mhi_driver, line + 4, sizeof(app.ps.mhi_driver));
        else if (strncmp(line, "skin=", 5) == 0) aw_strlcpy(app.skin, line + 5, sizeof(app.skin));
        else if (strncmp(line, "skinopt=", 8) == 0) {
            int sc = 1, e = 0, p = 1, sh = 0, rp = 1, rem = 0, vm = 0;
            if (sscanf(line + 8, "%d %d %d %d %d %d %d", &sc, &e, &p, &sh, &rp, &rem, &vm) >= 5) {
                /* the size: 100, 150 or 200 (%); 1 and 2 from before 1.2 */
                app.skin_scale = sc == 2 || sc == 200 ? 4 : sc == 150 ? 3 : 2;
                app.skin_eq = e ? 1 : 0;
                app.skin_pl = p ? 1 : 0;
                app.shuffle = sh ? 1 : 0;
                app.repeat = rp ? 1 : 0;
                sk_remaining = rem ? 1 : 0;
                sk_vis = vm >= 0 && vm < SKV_STYLE + VIZ_STYLES - 1 ? vm : 0;
            }
        } else if (strncmp(line, "skinsmooth=", 11) == 0) {
            skinwin_smooth = atoi(line + 11) ? 1 : 0;
        } else if (strncmp(line, "figs=", 5) == 0) {
            int f = atoi(line + 5), k;
            for (k = 0; k < 7; k++) if (fig_choices[k] == f) fig_every = f;
        } else if (strncmp(line, "dsphalf=", 8) == 0) {
            app.ps.dsp_half = atoi(line + 8) ? 1 : 0;
        } else if (strncmp(line, "snap=", 5) == 0) {
            int x, y, w, h;
            if (sscanf(line + 5, "%d %d %d %d", &x, &y, &w, &h) == 4 && x >= 0 && w >= 280 && h >= 130) {
                snap_x = x; snap_y = y; snap_w = w; snap_h = h;
            }
        } else if (strncmp(line, "paula=", 6) == 0) {
            app.ps.paula = atoi(line + 6) ? 1 : 0;
        } else if (strncmp(line, "paula2ahi=", 10) == 0) {
            paula2ahi = atoi(line + 10) ? 1 : 0;
        } else if (strncmp(line, "logwin=", 7) == 0) {
            log_win = atoi(line + 7) ? 1 : 0;
        } else if (strncmp(line, "titlemove=", 10) == 0) {
            title_move = atoi(line + 10) ? 1 : 0;
        } else if (strncmp(line, "netwin=", 7) == 0) {
            int k = atoi(line + 7);
            if (k == 32 || k == 64 || k == 128) src_rcvbuf_kb = k;   /* 8, 16: back to 32 */
        } else if (strncmp(line, "eq=", 3) == 0) {
            int v[12], k;
            if (sscanf(line + 3, "%d %d %d %d %d %d %d %d %d %d %d %d", &v[0], &v[1], &v[2], &v[3], &v[4], &v[5],
                       &v[6], &v[7], &v[8], &v[9], &v[10], &v[11]) == 12) {
                app.ps.eq_on = v[0] ? 1 : 0;
                app.ps.eq_pre = (signed char)(v[1] < -12 ? -12 : v[1] > 12 ? 12 : v[1]);
                for (k = 0; k < 10; k++) app.ps.eq_band[k] = (signed char)(v[k + 2] < -12 ? -12 : v[k + 2] > 12 ? 12 : v[k + 2]);
            }
        }
    }
    app.ps.eq_seq++;
    Close(fh);
}

/* the settings as the file's text. settings_only: without the window's
   place and size, to see whether any setting has changed */
static void prefs_text(char *b, BOOL settings_only)
{
    struct Window *w = settings_only ? NULL : app.win;
    sprintf(b, "%d %d %d %d %d %d %d %d %d %d %d %d %d %d %d %d %d %d\n", app.theme, app.mode, app.volume,
            w ? w->LeftEdge : -1, w ? w->TopEdge : -1,
            w ? (skin_mode ? norm_w : CW) : 480, w ? (skin_mode ? norm_h : CH) : 220, app.decoder, app.dspvis, app.winstyle, app.hq, app.visoff, app.slowfps, app.timings, app.ppcgfx, app.ps.mhi_eq, app.direct, app.armgfx);
    strcat(b, "mhi=");
    strcat(b, app.ps.mhi_driver);
    strcat(b, "\nskin=");
    strcat(b, app.skin);
    b += strlen(b);
    sprintf(b, "\nskinopt=%d %d %d %d %d %d %d\n", app.skin_scale * 50, app.skin_eq, app.skin_pl,
            app.shuffle, app.repeat, sk_remaining, sk_vis);
    b += strlen(b);
    sprintf(b, "skinsmooth=%d\nfigs=%d\ndsphalf=%d\n", skinwin_smooth, fig_every, app.ps.dsp_half);
    b += strlen(b);
    if (snap_x >= 0) sprintf(b, "snap=%d %d %d %d\n", snap_x, snap_y, snap_w, snap_h);
    b += strlen(b);
    /* (chosen, but it couldn't be turned on this time: still chosen) */
    sprintf(b, "paula=%d\npaula2ahi=%d\nlogwin=%d\ntitlemove=%d\nnetwin=%d\n", app.ps.paula, paula2ahi || paula2ahi_failed, log_win, title_move, src_rcvbuf_kb);
    b += strlen(b);
    sprintf(b, "eq=%d %d %d %d %d %d %d %d %d %d %d %d\n", app.ps.eq_on, app.ps.eq_pre,
            app.ps.eq_band[0], app.ps.eq_band[1], app.ps.eq_band[2], app.ps.eq_band[3], app.ps.eq_band[4],
            app.ps.eq_band[5], app.ps.eq_band[6], app.ps.eq_band[7], app.ps.eq_band[8], app.ps.eq_band[9]);
}

static char prefs_saved[PREFS_MAX];     /* the settings in the file */

/* a new file first, then it takes the old one's place: the settings are
   never half written. (The rename: if it fails the next start reads .new) */
static BOOL write_prefs(const char *name, const char *tmp, const char *text)
{
    LONG n = strlen(text);
    BPTR fh = Open((STRPTR)tmp, MODE_NEWFILE);
    BOOL ok;
    if (!fh) return FALSE;
    ok = Write(fh, (APTR)text, n) == n;
    if (!Close(fh)) ok = FALSE;
    if (!ok) { DeleteFile((STRPTR)tmp); return FALSE; }
    DeleteFile((STRPTR)name);
    return Rename((STRPTR)tmp, (STRPTR)name) != 0;
}

static void save_prefs(void)
{
    char *text = AllocVec(PREFS_MAX, MEMF_ANY);
    struct Process *me = (struct Process *)FindTask(NULL);
    APTR old = me->pr_WindowPtr;
    if (!text) return;
    prefs_text(text, FALSE);
    me->pr_WindowPtr = (APTR)-1;                /* (no "please insert" requesters) */
    if (!write_prefs(PREFS_FILE, PREFS_FILE ".new", text)) {
        BPTR l = CreateDir((STRPTR)PREFS_DIR);  /* not there yet */
        if (l) UnLock(l);
        if (!write_prefs(PREFS_FILE, PREFS_FILE ".new", text))
            write_prefs(OLD_PREFS_FILE, OLD_PREFS_FILE ".new", text);      /* no ENVARC: to write to */
    }
    me->pr_WindowPtr = old;
    FreeVec(text);
    prefs_text(prefs_saved, TRUE);
}

/* once a second: settings that were changed are saved when they have stayed
   the same for 3 seconds (not at every step of the volume) */
static void prefs_watch(void)
{
    static char last[PREFS_MAX], now[PREFS_MAX];
    static int still;
    prefs_text(now, TRUE);
    if (!prefs_saved[0]) strcpy(prefs_saved, now);      /* as they were read */
    if (strcmp(now, last)) { strcpy(last, now); still = 0; }
    else if (still < 100) still++;
    if ((prefs_move || strcmp(now, prefs_saved)) && still >= 3 && app.win) { prefs_move = FALSE; save_prefs(); }
}

static void default_stations(void)
{
    pl_add(&app.pl, "http://ice1.somafm.com/vaporwaves-128-mp3", "SomaFM Vaporwaves");
    pl_add(&app.pl, "http://ice1.somafm.com/groovesalad-128-mp3", "SomaFM Groove Salad");
    pl_add(&app.pl, "http://ice1.somafm.com/defcon-128-mp3", "SomaFM DEF CON Radio");
    pl_add(&app.pl, "http://ice1.somafm.com/spacestation-128-mp3", "SomaFM Space Station");
    pl_add(&app.pl, "http://stream.radioparadise.com/mp3-128", "Radio Paradise");
}

/* files given on the command line or as Workbench project icons */
static int add_args(int argc, char **argv)
{
    int added = 0, i;
    if (argc > 1) {
        for (i = 1; i < argc; i++) {
            /* the player process has its own current directory, so make
               relative names absolute */
            char path[512];
            BPTR lock = Lock((STRPTR)argv[i], ACCESS_READ);
            if (lock) {
                if (!NameFromLock(lock, (STRPTR)path, sizeof(path))) aw_strlcpy(path, argv[i], sizeof(path));
                UnLock(lock);
            } else
                aw_strlcpy(path, argv[i], sizeof(path));
            if (pl_add(&app.pl, path, NULL)) added++;
        }
    } else if (argc == 0 && argv) {
        struct WBStartup *wbs = (struct WBStartup *)argv;
        char path[512];
        for (i = 1; i < wbs->sm_NumArgs; i++) {
            struct WBArg *a = &wbs->sm_ArgList[i];
            if (!a->wa_Lock || !NameFromLock(a->wa_Lock, (STRPTR)path, sizeof(path))) continue;
            AddPart((STRPTR)path, a->wa_Name, sizeof(path));
            if (pl_add(&app.pl, path, NULL)) added++;
        }
    }
    return added;
}

/* ------------------------------------------------------------------ */

/* ------------------------------------------------------------------ */
/* the main window: borderless "widget" or a standard Workbench window  */
/* ------------------------------------------------------------------ */

static const ULONG main_idcmp = IDCMP_MOUSEBUTTONS | IDCMP_MOUSEMOVE | IDCMP_NEWSIZE | IDCMP_REFRESHWINDOW |
                                IDCMP_VANILLAKEY | IDCMP_RAWKEY | IDCMP_CLOSEWINDOW | IDCMP_MENUPICK |
                                IDCMP_ACTIVEWINDOW;

/* left/top of the window, cw/ch the size of its content */
static BOOL open_main_window(WORD left, WORD top, WORD cw, WORD ch)
{
    hq_force_full = 1;
    if (cw < 280) cw = 280;
    if (ch < 130) ch = 130;
    skin_mode = skin_wanted();
    if (skin_mode) {
        /* a Winamp skin: its own size, and nothing of ours around it */
        WORD sw = SKW_SIZE(SKW_W, app.skin_scale), sh = SKW_SIZE(skin_h(), app.skin_scale);
        if (sh > app.scr->Height) sh = app.scr->Height;
        if (top + sh > app.scr->Height) top = app.scr->Height - sh;
        if (left + sw > app.scr->Width) left = app.scr->Width - sw;
        if (top < 0) top = 0;
        if (left < 0) left = 0;
        app.win = OpenWindowTags(NULL,
            WA_Left, left, WA_Top, top,
            WA_Width, sw, WA_Height, sh,
            WA_MinWidth, SKW_W, WA_MinHeight, SKW_MAINH,
            WA_MaxWidth, ~0, WA_MaxHeight, ~0,
            WA_Borderless, TRUE,
            WA_Activate, TRUE,
            WA_NewLookMenus, TRUE,
            WA_ReportMouse, TRUE,
            WA_SimpleRefresh, TRUE,
            WA_ScreenTitle, AWT "AmiWave " AW_VERSION,
            WA_PubScreen, AWT app.scr,
            WA_IDCMP, main_idcmp,
            TAG_DONE);
    } else if (app.winstyle == WS_STANDARD) {
        app.win = OpenWindowTags(NULL,
            WA_Left, left, WA_Top, top,
            WA_InnerWidth, cw, WA_InnerHeight, ch,
            WA_MaxWidth, ~0, WA_MaxHeight, ~0,
            WA_DragBar, TRUE,
            WA_DepthGadget, TRUE,
            WA_CloseGadget, TRUE,
            WA_SizeGadget, TRUE,
            WA_SizeBBottom, TRUE,
            WA_Activate, TRUE,
            WA_NewLookMenus, TRUE,
            WA_ReportMouse, TRUE,
            WA_SimpleRefresh, TRUE,
            WA_AutoAdjust, TRUE,
            WA_Title, AWT "AmiWave",
            WA_ScreenTitle, AWT "AmiWave " AW_VERSION,
            WA_PubScreen, AWT app.scr,
            WA_IDCMP, main_idcmp,
            TAG_DONE);
        if (app.win)
            WindowLimits(app.win, 280 + app.win->BorderLeft + app.win->BorderRight,
                         130 + app.win->BorderTop + app.win->BorderBottom, ~0, ~0);
    } else {
        app.win = OpenWindowTags(NULL,
            WA_Left, left, WA_Top, top,
            WA_Width, cw, WA_Height, ch,
            WA_MinWidth, 280, WA_MinHeight, 130,
            WA_MaxWidth, ~0, WA_MaxHeight, ~0,
            WA_Borderless, TRUE,
            WA_Activate, TRUE,
            WA_NewLookMenus, TRUE,
            WA_ReportMouse, TRUE,
            WA_SimpleRefresh, TRUE,
            WA_AutoAdjust, TRUE,
            /* no window title: with one, Intuition gives even a borderless
               window a title bar, above our own frame (and its text can run
               out of the bar with a tall screen font) */
            WA_ScreenTitle, AWT "AmiWave " AW_VERSION,
            WA_PubScreen, AWT app.scr,
            WA_IDCMP, main_idcmp,
            TAG_DONE);
    }
    if (!app.win) return FALSE;

    hq_active = (app.hq || skin_mode) && hq_possible();
    if (skin_mode && !hq_active) skin_mode = 0;
    if (skin_mode && !skinwin_setup(&skw, &skin_cur, app.skin_scale, app.skin_eq, app.skin_pl)) skin_mode = 0;
    setup_menus();
    if (!alloc_offscreen()) { start_fail = "not enough memory for the window's picture"; return FALSE; }
    do_layout();
    render();
    if (app.winstyle == WS_STANDARD && disp_title[0]) {
        strcpy(wintitle, "AmiWave - ");
        strncat(wintitle, disp_title, AW_STR - 1);
        SetWindowTitles(app.win, (UBYTE *)wintitle, (UBYTE *)~0);
    }
    return TRUE;
}

static void close_main_window(void)
{
    if (!app.win) return;
    free_menus();
    free_offscreen();
    hq_free();
    ppcgfx_close(ppc_gfx);
    ppc_gfx = NULL;
    armgfx_close(arm_gfx);
    arm_gfx = NULL;
    CloseWindow(app.win);
    app.win = NULL;
}

/* switch between the window styles, keeping the place and size */
static void reopen_main_window(void)
{
    WORD left = app.win->LeftEdge, top = app.win->TopEdge, cw = CW, ch = CH;
    if (skin_mode) { cw = norm_w; ch = norm_h; }      /* back to the size it had */
    else { norm_w = cw; norm_h = ch; }
    reopen_pending = FALSE;
    pressed = hover_press = -1;
    dragging = resizing = 0;
    close_main_window();
    if (!open_main_window(left, top, cw, ch)) {
        /* fall back to the other style rather than vanish */
        app.winstyle = app.winstyle == WS_STANDARD ? WS_BORDERLESS : WS_STANDARD;
        if (!open_main_window(left, top, cw, ch)) { quit = TRUE; reopen_failed = 1; }
    }
}

/* with ENV:AmiWave/Debug set, AmiWave says in the Shell what it is doing
   while it starts (to find where a start goes wrong) */
static int dbg_on = -1;
static int from_shell;
#ifdef __amigaos4__
/* OS4 start-up trace: these run before main(), around the start-up code
   that opens the system libraries, so a start that ends silently shows
   which side of it stopped. Only with ENV:AmiWave/Debug set. */
static int ctor_dbg(void)
{
    char v[8];
    return IDOS && GetVar((STRPTR)"AmiWave/Debug", (STRPTR)v, sizeof(v), 0) >= 0;
}
static void __attribute__((constructor(101))) aw_ctor_first(void)
{
    if (ctor_dbg()) { PutStr((STRPTR)"AmiWave: start-up begins\n"); FFlush(Output()); }
}
static void __attribute__((constructor(65000))) aw_ctor_last(void)
{
    if (ctor_dbg()) { PutStr((STRPTR)"AmiWave: start-up nearly done\n"); FFlush(Output()); }
}
#endif

static void dbg(const char *what)
{
    if (dbg_on < 0) {
        char v[8];
        dbg_on = GetVar((STRPTR)"AmiWave/Debug", (STRPTR)v, sizeof(v), 0) >= 0;
    }
    {                                   /* the log window keeps them all */
        char l[200];
        sprintf(l, "AmiWave: %.180s\n", what);
        aw_logwin_put(l);
    }
    /* in the Shell too with ENV:AmiWave/Debug, but only when started from
       one: from Workbench Output() would open a console window of its own */
    if (dbg_on && from_shell && Output()) {
        PutStr((STRPTR)"AmiWave: ");
        PutStr((STRPTR)what);
        PutStr((STRPTR)"\n");
#ifdef __amigaos4__
        FFlush(Output());
#else
        Flush(Output());
#endif
    }
}

/* says why AmiWave can't start: in the Shell it was started from, or in a
   requester when it came from Workbench */
static void say_fail(int from_wb)
{
    if (!start_fail) start_fail = "AmiWave couldn't start (out of memory?)";
    if (!from_wb && Output()) {
        PutStr((STRPTR)"AmiWave: ");
        PutStr((STRPTR)start_fail);
        PutStr((STRPTR)"\n");
    } else {
        struct EasyStruct es;
        es.es_StructSize = sizeof(es);
        es.es_Flags = 0;
        es.es_Title = (STRPTR)"AmiWave";
        es.es_TextFormat = (STRPTR)"%s";
        es.es_GadgetFormat = (STRPTR)"OK";
        EasyRequest(NULL, &es, NULL, AWT start_fail);
    }
}

#include "bigstack.h"

static int real_main(int argc, char **argv)
{
    BYTE sigbit = -1;
    int rc = 20, newargs;
    LONG first_new;

    memset(&app, 0, sizeof(app));
    app.cur = -1;
    app.volume = 64;
    app.dspvis = 1;
    app.hq = 1;
    app.ppcgfx = 1;
    app.direct = 1;
    app.armgfx = 1;
    app.repeat = 1;
    app.skin_scale = 2;            /* in halves: normal size */
    app.skin_eq = app.skin_pl = 1;
    pl_init(&app.pl);
    pl_init(&app.favs);
    InitSemaphore(&app.ps.lock);
    (void)version;

    from_shell = argc > 0;
    logwin_init();                  /* its lines are kept from the start */
    dbg("main started");
    load_prefs();
    if (paula2ahi && !p2a_enable(1, NULL, 0)) { paula2ahi = 0; paula2ahi_failed = 1; }
    dbg("prefs read");
    norm_w = pref_w;
    norm_h = pref_h;
    skin_scan();
    skin_apply();
    dbg(AW_VERSION " (" AW_DATE AW_BUILD ")");
    dbg("skins looked at");
    pl_load(&app.pl, PLAYLIST_FILE);
    pl_load(&app.favs, FAVS_FILE);
    first_new = app.pl.count;
    newargs = add_args(argc, argv);
    if (app.pl.count == 0) default_stations();
    dbg("playlist read");

    sigbit = AllocSignal(-1);
    if (sigbit < 0) { start_fail = "no free signal"; goto out; }
    app.ps.gui_task = FindTask(NULL);
    app.ps.gui_sigmask = 1UL << sigbit;
    app.ps.volume = app.volume;
    app.ps.decoder_pref = app.decoder;

    dbg("starting the player");
    if (!player_start(&app.ps)) {
        start_fail = "can't start the player process";
        goto out;
    }

    dbg("player started");
    app.scr = LockPubScreen(NULL);
    if (!app.scr) { start_fail = "can't lock the Workbench screen"; goto out; }

    if (snap_x >= 0) { pref_x = snap_x; pref_y = snap_y; pref_w = snap_w; pref_h = snap_h; }   /* a snapshot wins */
    if (pref_x < 0 || pref_x + pref_w > app.scr->Width) pref_x = (app.scr->Width - pref_w) / 2;
    if (pref_y < 0 || pref_y + pref_h > app.scr->Height) pref_y = (app.scr->Height - pref_h) / 3;
    if (pref_w > app.scr->Width) pref_w = app.scr->Width;
    if (pref_h > app.scr->Height) pref_h = app.scr->Height;

    CyberGfxBase = OpenLibrary((STRPTR)"cybergraphics.library", 40);   /* RTG, optional */
#ifdef __amigaos4__
    if (CyberGfxBase) {
        ICyberGfx = (struct CyberGfxIFace *)GetInterface(CyberGfxBase, "main", 1, NULL);
        if (!ICyberGfx) { CloseLibrary(CyberGfxBase); CyberGfxBase = NULL; }
    }
#endif
    dbg("opening the window");
    if (!open_main_window(pref_x, pref_y, pref_w, pref_h)) {
        if (!start_fail) start_fail = "can't open the window";
        UnlockPubScreen(NULL, app.scr);
        goto out;
    }
    UnlockPubScreen(NULL, app.scr);

    timerport = CreateMsgPort();
    if (timerport) timereq = (struct timerequest *)CreateIORequest(timerport, sizeof(struct timerequest));
    if (timereq && OpenDevice((STRPTR)TIMERNAME, UNIT_VBLANK, (struct IORequest *)timereq, 0) == 0) {
        TimerBase = (void *)timereq->tr_node.io_Device;
#ifdef __amigaos4__
        ITimer = (void *)GetInterface((struct Library *)TimerBase, "main", 1, NULL);
        if (!ITimer) TimerBase = NULL;
#endif
        t_window_start = eclock();
    } else {
        if (timereq) DeleteIORequest((struct IORequest *)timereq);
        timereq = NULL;
        start_fail = "can't open timer.device";
        goto out;
    }

    if (app.dspvis && !USES_DSP(app.decoder)) {
        char err[128];
        dspvis_open(err);         /* quietly falls back to the CPU */
    }

    dbg("window open, timer running");
    obtain_pens();
    render();
    dbg("first frame drawn");
    if (log_win && !logwin_open()) log_win = 0;

    if (newargs > 0) app_play(first_new);

    /* numbers for DSPMonitor, ARMMonitor and PPCMonitor */
    meter = AllocVec(sizeof(*meter), MEMF_PUBLIC | MEMF_CLEAR);
    if (meter) {
        InitSemaphore(&meter->sem);
        meter->sem.ss_Link.ln_Name = (char *)AW_METER_NAME;
        meter->version = AW_METER_VERSION;
        AddSemaphore(&meter->sem);
    }

    start_timer();
    rc = 0;
    dbg("running");

    while (!quit) {
        ULONG winsig = 1UL << app.win->UserPort->mp_SigBit;
        ULONG timsig = 1UL << timerport->mp_SigBit;
        ULONG plsig = plwin_sigmask();
        ULONG rsig = radiowin_sigmask();
        ULONG esig = envwin_sigmask();
        ULONG lsig = logwin_sigmask();
        ULONG sigs = Wait(winsig | timsig | plsig | rsig | esig | lsig | app.ps.gui_sigmask | SIGBREAKF_CTRL_C);

        if (sigs & SIGBREAKF_CTRL_C) { dbg("Ctrl-C"); quit = TRUE; }
        if (sigs & app.ps.gui_sigmask) status_changed();
        if (sigs & winsig) handle_window();
        if (reopen_pending) reopen_main_window();
        if (quit) break;
        if (plsig && (sigs & plsig)) plwin_handle();
        if (rsig && (sigs & rsig)) radiowin_handle(sigs);
        if (esig && (sigs & esig)) envwin_handle();
        if (lsig && (sigs & lsig) && logwin_handle(sigs)) { log_win = 0; sync_menus(); }
        if (sigs & timsig) {
            if (CheckIO((struct IORequest *)timereq)) {
                WaitIO((struct IORequest *)timereq);
                timer_pending = FALSE;
                tick_count++;
                app.ps.spec_off = app.visoff && !beat_heard;    /* MHI: no spectra while nothing shows them */
                timing_roll();
                if (dsp_share_due && !--dsp_share_due) dsp_share();
                if (tick_count % 2 == 0) dsp_busy_pct = dspmp3_busy();    /* 25 times a second */
                if (app.ps.player_task) player_watch_card(&app.ps);
                if (tick_count % 50 == 25) prefs_watch();
                if (tick_count % 50 == 0) {     /* the player stuck in something: say where */
                    static ULONG last_beat, still;
                    static int last_state;
                    ULONG b = aw_player_beat;
                    BOOL opening = disp_state == PS_CONNECTING || disp_state == PS_BUFFERING;
                    if ((disp_state != PS_PLAYING && !opening) || disp_state != last_state || b != last_beat) still = 0;
                    else if (++still >= (opening ? 10 : 4)) {
                        const char *w = (const char *)aw_player_where;
                        char l[160];
                        sprintf(l, "The player isn't moving: %.100s", w ? w : opening ? "connecting" : "decoding");
                        aw_strlcpy(dsp_note, l, sizeof(dsp_note));
                        decoder_note = 60;
                        if (still == (opening ? 10 : 4)) aw_log_line(l);        /* once each time */
                    }
                    last_beat = b;
                    last_state = disp_state;
                }
                {   /* a long gap between ticks: the GUI (or the whole Amiga) was stuck */
                    static ULONG last, since;
                    struct DateStamp ds;
                    ULONG now;
                    DateStamp(&ds);
                    now = (ULONG)ds.ds_Days * 4320000UL + (ULONG)ds.ds_Minute * 3000UL + (ULONG)ds.ds_Tick;
                    if (last && now - last > gui_stall) { gui_stall = now - last; since = 0; }
                    if (gui_stall && ++since > 25 * 60) gui_stall = 0;     /* shown for a minute */
                    last = now;
                }
                if (meter) {
                    meter->dsp_active = dspvis_active();
                    meter->dsp_frames = dspvis_done_frames;
                    meter->dec_pct = dsp_busy_pct;
                    meter->dec_mode = (app.ps.dsp_imdct ? AW_DEC_IMDCT : 0) |
                                      (strstr(disp_decoder, "half") ? AW_DEC_HALF : 0);
                    meter->arm_active = arm_gfx && app.armgfx && arm_scr_ok;
#if defined(__amigaos4__) || defined(__MORPHOS__)
                    meter->ppc_native = 1;
                    meter->ppc_dec_pm = disp_state == PS_PLAYING ? (LONG)app.ps.dec_pm : -1;
                    meter->ppc_draw_pm = (LONG)t_load * 10;
#elif !defined(AW_NO_PPC)
                    meter->ppc_dec_pm = disp_state == PS_PLAYING && strcmp(disp_decoder, "PPC") == 0 ? (LONG)app.ps.dec_pm : -1;
                    meter->ppc_draw_pm = ppc_gfx && app.ppcgfx && hq_active ? (LONG)ppcgfx_busy_pm(ppc_gfx) : -1;
#else
                    meter->ppc_dec_pm = meter->ppc_draw_pm = -1;
#endif
                }
                if (meter) meter_guest();
                ppc_collect();          /* the frame the PPC drew since the last tick */
                arm_collect();
                /* nothing playing: after 3 seconds (everything has fallen)
                   the visualiser stands still and costs nothing */
                if (disp_state == PS_PLAYING) idle_ticks = 0;
                else if (idle_ticks < 1000) idle_ticks++;
                if (!app.visoff && idle_ticks < 75) {
                    ULONG f0 = eclock();
                    update_vis();
                    t_acc_fft += eclock() - f0;
                }
                else { viz_ms += 40; if (seek_show > 0) seek_show--; }
                if (decoder_note > 0) decoder_note--;
                /* 12 fps: draw every other tick; no visualiser: twice a second */
                if (app.ui_hold > 0) app.ui_hold--;     /* a list scrolls in another window */
                else if ((app.visoff || idle_ticks >= 75) ? (tick_count % 12) == 0 || seeking ||
                                                            (hq_active && !skin_mode && title_slides() && (tick_count & 1) == 0) ||
                                                            (skin_mode && (tick_count & 1) == 0)   /* the title scrolls */
                               : !app.slowfps || (tick_count & 1) == 0 || seeking)
                    render_frame(1);
                start_timer();
            }
        }
    }

out:
    if (rc) say_fail(argc == 0);
    else dbg(reopen_failed ? "quits: the window couldn't be opened again" : "quits");
    if (meter) {
        RemSemaphore(&meter->sem);
        ObtainSemaphore(&meter->sem);       /* anyone still reading is done */
        ReleaseSemaphore(&meter->sem);
        FreeVec(meter);
        meter = NULL;
    }
    dspvis_close();
#ifdef __mc68000__
    if (aw_layers) CloseLibrary(aw_layers);
#endif
    if (app.ps.player_task) player_quit(&app.ps);
    p2a_enable(0, NULL, 0);                 /* after the player: mhimdev is closed */
    plwin_close();
    plwin_cleanup();
    radiowin_cleanup();
    envwin_close();
    logwin_close();
    skinwin_free(&skw);
    if (skin_loaded) skin_free(&skin_cur);
    if (timereq) {
        if (timer_pending) {
            AbortIO((struct IORequest *)timereq);
            WaitIO((struct IORequest *)timereq);
        }
#ifdef __amigaos4__
        if (ITimer) DropInterface((struct Interface *)ITimer);
        ITimer = NULL;
#endif
        TimerBase = NULL;
        CloseDevice((struct IORequest *)timereq);
        DeleteIORequest((struct IORequest *)timereq);
    }
    if (timerport) DeleteMsgPort(timerport);
    if (app.win) {
        save_prefs();
        release_pens();
        warmup_window(0);
        close_main_window();
        close_fonts();
        pl_save(&app.pl, PLAYLIST_FILE);
    }
    if (hq_fb) FreeVec(hq_fb);
#ifdef __amigaos4__
    if (ICyberGfx) DropInterface((struct Interface *)ICyberGfx);
#endif
    p96_free();
    if (CyberGfxBase) CloseLibrary(CyberGfxBase);
    pl_clear(&app.pl);
    pl_clear(&app.favs);
    if (sigbit >= 0) FreeSignal(sigbit);
    return rc;
}

AW_MAIN(real_main)
