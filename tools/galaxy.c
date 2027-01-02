/*
 * DSP Galaxy: stars that pull on each other, in a window on Workbench, moving
 * to the beat of what AmiWave plays. The AA3000+'s DSP3210 does the gravity
 * and says where each star is in the window (PROGDIR:DSPGalaxy.dsp, made by
 * tools/gendspgalaxy.py); the 68k only paints them.
 *
 * The galaxies, the view and the pixels are in galaxy.h; what it shares with
 * the Fractals (the DSP, AmiWave, the screen) in fractalsys.h. It shares the
 * DSP with AmiWave as DSP Fractal does.
 *
 * Start from Workbench or a Shell; close the window to quit.
 */
#include <exec/types.h>
#include "awversion.h"
#include <exec/memory.h>
#include <exec/io.h>
#include <exec/execbase.h>
#include <dos/dos.h>
#include <dos/var.h>
#include <devices/timer.h>
#include <libraries/gadtools.h>
#include <devices/inputevent.h>
#include <intuition/intuition.h>
#include <intuition/screens.h>
#include <graphics/gfxbase.h>
#include <proto/exec.h>
#include <proto/dos.h>
#include <proto/intuition.h>
#include <proto/graphics.h>
#include <proto/gadtools.h>
#include <proto/timer.h>
#include <clib/alib_protos.h>
#include <string.h>
#include <stdlib.h>
#include <stdio.h>
#include "meter.h"
#include "bigstack.h"
#include "fractal.h"
#include "galaxy.h"

#define FRACTAL_DSP
#define TITLE     "DSP Galaxy"
#define VERNAME   "DSPGalaxy"
#define MODNAME   "DSPGalaxy.dsp"
#define DSP_ENTRY "galaxymain"
#define DSP_JOB   GJob
#define SNAPVAR   "AmiWave/" VERNAME ".win"
#define SETVAR    "AmiWave/" VERNAME

static const char version[] __attribute__((used)) = AW_VERSTAG(VERNAME) " part of AmiWave";

#include "fractalsys.h"

/* ---- the settings ---- */
static int set_random = 1, set_scene, set_turn = 1, set_theme, set_mix, set_beat = 1, set_many = 1, set_trails = 2, set_speed = 1,
           set_mass = 1, paused;
#define NSET 10

/* ---- the DSP's part ---- */

/* Chip RAM, where the DSP gets at it: the stars, where they are in the window
   (one being written, one being read), the masses */
#define OUT_BYTES  (NMAX * 8)
#define CHIP_BYTES (NMAX * 24 + OUT_BYTES * 2 + (SMAX + 8) * 4)
static UBYTE *chip;
static struct GOut *gout[2];
static ULONG *gmass;
static struct Galaxy gal;
static struct GView view;
static struct GJob job;
static ULONG seq, t_job, t_start, step = 500, busy_t, part_t, part_n;
static int stars_ours = 1;              /* the 68k has changed the stars since the last job */
static int pending, half, asp_x = 1, asp_y = 1;
static LONG job_middle;                 /* GOut.near at the middle's depth, as the job has it */

static BOOL eng_init(void)
{
    chip = AllocMem(CHIP_BYTES, MEMF_CHIP | MEMF_PUBLIC | MEMF_CLEAR);
    if (!chip) return FALSE;
    gal.star = (ULONG *)chip;
    gout[0] = (struct GOut *)(chip + NMAX * 24);
    gout[1] = (struct GOut *)(chip + NMAX * 24 + OUT_BYTES);
    gmass = (ULONG *)(chip + NMAX * 24 + OUT_BYTES * 2);
    return meter_open(GALAXY_METER_NAME);
}

static void eng_exit(void)
{
    dsp_close();
    meter_close();
    if (chip) FreeMem(chip, CHIP_BYTES);        /* (the DSP has stopped) */
}

/* once a second */
static void eng_meter(const char *what)
{
    ULONG t = since(busy_since);
    meter_say(running && t ? (LONG)((unsigned long long)busy_t * 100 / t) : running ? 0 : -1, what);
    busy_t = 0;
    busy_since = now();
}

/* one step on: dt of the stars' time (0: only the view) */
static void eng_start(LONG dt, LONG zoom)
{
    static const LONG rate[3] = { Q16(0.13), Q16(0.30), Q16(0.60) };
    const ULONG *s = (const ULONG *)&job;
    volatile ULONG *d = (volatile ULONG *)fin;
    LONG f;
    int i;
    dt = paused ? 0 : (LONG)((ULONG)(g_mul(rate[set_speed], scene_of[gal.scene].pace)) * (ULONG)dt / 10000);
    if (dt > Q16(0.03)) dt = Q16(0.03);         /* (longer steps would throw stars out) */
    make_gjob(&job, &gal, &view, dt, zoom, pw, ph, asp_x, asp_y, gmass);
    /* never more than there is room for */
    if ((job.blocks + 2) * BLOCK > NMAX || (job.batches + 2) * job.n > SMAX) return;
    job.seq = ++seq;
    job.state = job.src = (ULONG)gal.star;
    job.out = (ULONG)gout[half];
    job.mass = (ULONG)gmass;
    f = unieee(job.foc, 8);                     /* pixels * 8 of the middle's depth */
    job_middle = f / ((view.wide * G_FAR) >> 8);
    for (i = 0; i < GJOB_LONGS; i++) d[i] = s[i];
    CacheClearE((APTR)fin, sizeof(job), CACRF_ClearD);
    CacheClearE((APTR)gmass, (SMAX + 8) * 4, CACRF_ClearD);
    if (stars_ours) CacheClearE((APTR)gal.star, NMAX * 24, CACRF_ClearD);
    stars_ours = 0;
    t_job = now();
    part_n = 0;
    pending = dev_cmd(DSP_TRIGGERINT1, NULL) == 0;
}

/* 1: the step is done; 0: not yet; -1: the DSP has stopped */
static int eng_poll(void)
{
    ULONG st = dsp_status(), took = since(t_job), all = job.blocks + 2;
    if (st == ST_DONE && fout->seq == seq) {
        /* done some time since we last looked: how long it took, from how far it was then */
        ULONG est = part_n ? (ULONG)((unsigned long long)part_t * all / part_n) : took * 3 / 4;
        if (est < part_t && part_n) est = part_t;
        if (est > took) est = took;
        busy_t += est;
        CacheClearE((APTR)gout[half], OUT_BYTES, CACRF_ClearD);
        return 1;
    }
    if (st == ST_DEAD || took > 50000) return -1;
    CacheClearE((APTR)fin, sizeof(job), CACRF_ClearD);
    part_n = (fin->out - job.out) / (BLOCK * 8);
    if (part_n > all) part_n = 0;
    part_t = took;
    return 0;
}

/* ---- the picture ---- */

static UBYTE *sky, *pix1;               /* galaxy.h's bytes, and the pixels */
static ULONG *pix4;
static int sky_w, sky_h, sky_mod;
static ULONG lut4[256];
static UBYTE lut1[256], fade_of[256];

static void drop_sky(void)
{
    if (sky) FreeVec(sky);
    if (pix4) FreeVec(pix4);
    if (pix1) FreeVec(pix1);
    sky = pix1 = NULL;
    pix4 = NULL;
    sky_w = sky_h = 0;
}

static BOOL make_sky(void)
{
    if (sky && sky_w == pw && sky_h == ph) return TRUE;
    drop_sky();
    sky_mod = (pw + 15) & ~15;
    sky = AllocVec(sky_mod * ph, MEMF_ANY | MEMF_CLEAR);
    if (rtg) pix4 = AllocVec(sky_mod * ph * 4, MEMF_ANY | MEMF_CLEAR);
    else pix1 = AllocVec(sky_mod * ph, MEMF_ANY | MEMF_CLEAR);
    if (!sky || (!pix4 && !pix1)) { drop_sky(); return FALSE; }
    if (pix1) memset(pix1, lut1[0], sky_mod * ph);
    sky_w = pw;
    sky_h = ph;
    return TRUE;
}

/* 256 colours or fewer: pens, 7 from dark to bright of each of the 4 */
#define NLEVEL 7
static LONG pens[4 * NLEVEL + 1];
static int have_pens;

static void drop_pens(void)
{
    int i;
    if (!have_pens) return;
    for (i = 0; i <= 4 * NLEVEL; i++) if (pens[i] >= 0) ReleasePen(cmap, pens[i]);
    have_pens = 0;
}

static void take_pens(int theme)
{
    int i;
    if (rtg) return;
    drop_pens();
    pens[4 * NLEVEL] = pen_for(0);
    for (i = 0; i < 4 * NLEVEL; i++) pens[i] = pen_for(gcolour(theme, (i / NLEVEL) << 6 | (4 + i % NLEVEL * 9), 0, 256));
    have_pens = 1;
    for (i = 0; i < 256; i++) {
        int v = i & 63, k = v / 9;
        LONG p = pens[v <= 1 ? 4 * NLEVEL : (i >> 6) * NLEVEL + (k > NLEVEL - 1 ? NLEVEL - 1 : k)];
        lut1[i] = (UBYTE)(p < 0 ? 0 : p);
    }
}

static void blit(struct Window *w)
{
    if (rtg) cgx_write(pix4, sky_mod * 4, w->RPort, 0, 0, pw, ph);
    else WriteChunkyPixels(w->RPort, 0, 0, pw - 1, ph - 1, pix1, sky_mod);
}

/* the star the user is about to throw, and how */
static void draw_throw(int x0, int y0, int x1, int y1)
{
    int dx = x1 - x0, dy = y1 - y0, n = abs(dx) > abs(dy) ? abs(dx) : abs(dy), i;
    for (i = 0; i <= n; i++) {
        int x = x0 + (n ? dx * i / n : 0), y = y0 + (n ? dy * i / n : 0);
        if (x >= 0 && y >= 0 && x < pw && y < ph && (i & 3) < 2) glow(sky + y * sky_mod + x, 1, 30);
    }
    glow_ball(sky, pw, ph, sky_mod, x0, y0, 4 + set_mass * 2, 3);
}

/* ---- the menus ---- */

enum { ID_SNAP = 1, ID_QUIT, ID_RANDOM, ID_NEXT, ID_AGAIN, ID_TURN, ID_IN, ID_OUT, ID_RESET, ID_MIX, ID_PAUSE,
       ID_BEAT = 20, ID_SPEED = 24, ID_MANY = 28, ID_TRAILS = 32, ID_MASS = 36, ID_THEME = 40, ID_SCENE = 60 };
static struct NewMenu menus[48 + NSCENES + NGTHEMES];
static struct Menu *strip;

static void build_menus(void)
{
    static const char *const beat[3] = { "Gentle", "Normal", "Wild" }, *const speed[3] = { "Slow", "Normal", "Fast" },
        *const many[3] = { "Few (fast)", "Normal", "Many" }, *const trails[3] = { "None", "Short", "Long" },
        *const mass[3] = { "Light", "Heavy", "Black hole" };
    struct NewMenu *m = menus;
    int i;
    m = add(m, NM_TITLE, TITLE, NULL, 0, 0);
    m = add(m, NM_ITEM, "Snapshot window", "S", ID_SNAP, 0);
    m = add(m, NM_ITEM, NULL, NULL, 0, 0);
    m = add(m, NM_ITEM, "Quit", "Q", ID_QUIT, 0);
    m = add(m, NM_TITLE, "Galaxy", NULL, 0, 0);
    m = add(m, NM_ITEM, "Random", "R", ID_RANDOM, 1);
    m = add(m, NM_ITEM, "Next", "N", ID_NEXT, 0);
    m = add(m, NM_ITEM, "From the start", "F", ID_AGAIN, 0);
    m = add(m, NM_ITEM, NULL, NULL, 0, 0);
    for (i = 0; i < NSCENES; i++) m = add(m, NM_ITEM, scene_of[i].name, NULL, ID_SCENE + i, 1);
    m = add(m, NM_TITLE, "Stars", NULL, 0, 0);
    m = add(m, NM_ITEM, "Pause", "P", ID_PAUSE, 1);
    m = add(m, NM_ITEM, NULL, NULL, 0, 0);
    m = add(m, NM_ITEM, "Time goes", NULL, 0, 0);
    for (i = 0; i < 3; i++) m = add(m, NM_SUB, speed[i], NULL, ID_SPEED + i, 1);
    m = add(m, NM_ITEM, "How many", NULL, 0, 0);
    for (i = 0; i < 3; i++) m = add(m, NM_SUB, many[i], NULL, ID_MANY + i, 1);
    m = add(m, NM_ITEM, "Trails", NULL, 0, 0);
    for (i = 0; i < 3; i++) m = add(m, NM_SUB, trails[i], NULL, ID_TRAILS + i, 1);
    m = add(m, NM_ITEM, "Throw with the mouse", NULL, 0, 0);
    for (i = 0; i < 3; i++) m = add(m, NM_SUB, mass[i], NULL, ID_MASS + i, 1);
    m = add(m, NM_TITLE, "View", NULL, 0, 0);
    m = add(m, NM_ITEM, "Turn by itself", "A", ID_TURN, 1);
    m = add(m, NM_ITEM, NULL, NULL, 0, 0);
    m = add(m, NM_ITEM, "Closer", "+", ID_IN, 0);
    m = add(m, NM_ITEM, "Further", "-", ID_OUT, 0);
    m = add(m, NM_ITEM, "As at first", "0", ID_RESET, 0);
    m = add(m, NM_TITLE, "Colours", NULL, 0, 0);
    m = add(m, NM_ITEM, "Change with the galaxy", "C", ID_MIX, 1);
    m = add(m, NM_ITEM, NULL, NULL, 0, 0);
    for (i = 0; i < NGTHEMES; i++) m = add(m, NM_ITEM, gtheme_name[i], NULL, ID_THEME + i, 1);
    m = add(m, NM_TITLE, "Beat", NULL, 0, 0);
    for (i = 0; i < 3; i++) m = add(m, NM_ITEM, beat[i], NULL, ID_BEAT + i, 1);
    add(m, NM_END, NULL, NULL, 0, 0);
}

static void check(struct MenuItem *it)
{
    for (; it; it = it->NextItem) {
        int id = (int)(ULONG)GTMENUITEM_USERDATA(it), on;
        if (it->SubItem) check(it->SubItem);
        if (!(it->Flags & CHECKIT)) continue;
        on = id == ID_RANDOM ? set_random : id == ID_TURN ? set_turn : id == ID_MIX ? set_mix : id == ID_PAUSE ? paused :
             id >= ID_SCENE ? id - ID_SCENE == set_scene : id >= ID_THEME ? id - ID_THEME == set_theme :
             id >= ID_MASS ? id - ID_MASS == set_mass : id >= ID_TRAILS ? id - ID_TRAILS == set_trails :
             id >= ID_MANY ? id - ID_MANY == set_many : id >= ID_SPEED ? id - ID_SPEED == set_speed : id - ID_BEAT == set_beat;
        if (on) it->Flags |= CHECKED;
        else it->Flags &= ~CHECKED;
    }
}

/* the ticks as things are now, and (by the user's doing) kept for next time */
static void settle(struct Window *w, int keep)
{
    struct Menu *m;
    if (strip) {
        ClearMenuStrip(w);
        for (m = strip; m; m = m->NextMenu) check(m->FirstItem);
        ResetMenuStrip(w, strip);
    }
    if (keep) {
        char v[64];
        sprintf(v, "%d %d %d %d %d %d %d %d %d %d", set_random, set_scene, set_turn, set_theme, set_mix, set_beat, set_many, set_trails,
                set_speed, set_mass);
        save_var(SETVAR, v);
    }
}

static void read_settings(void)
{
    char v[64];
    int q[NSET];
    if (GetVar((STRPTR)SETVAR, (STRPTR)v, sizeof(v), GVF_GLOBAL_ONLY) <= 0 ||
        sscanf(v, "%d %d %d %d %d %d %d %d %d %d", q, q + 1, q + 2, q + 3, q + 4, q + 5, q + 6, q + 7, q + 8, q + 9) != NSET) return;
#define OK(i, n) (q[i] >= 0 && q[i] < (n))
    if (!OK(1, NSCENES) || !OK(3, NGTHEMES) || !OK(5, 3) || !OK(6, 3) || !OK(7, 3) || !OK(8, 3) || !OK(9, 3)) return;
    set_random = q[0] != 0; set_scene = q[1]; set_turn = q[2] != 0; set_theme = q[3]; set_mix = q[4] != 0;
    set_beat = q[5]; set_many = q[6]; set_trails = q[7]; set_speed = q[8]; set_mass = q[9];
}

static void first_view(void)
{
    view.wide = scene_of[set_scene].wide;
    view.tilt = scene_of[set_scene].tilt;
}

/* closer by f/16 */
static void zoom_by(int f)
{
    LONG v = view.wide / 16 * f;
    if (v >= Q16(0.15) && v <= Q16(12)) view.wide = v;
}

static int real_main(int argc, char **argv)
{
    static char title[2][96];           /* the one showing and the next: Intuition keeps the pointer */
    static const LONG throw_mass[3] = { 838861, 5033165, 16777216 };    /* 0.05, 0.3, 1 */
    int tsel = 0;
    APTR vi = NULL;
    LONG sx = -1, sy = -1, sw = 0, sh = 0, punch = 0, old_pri;
    struct Screen *scr = NULL;
    struct DrawInfo *dri = NULL;
    struct Window *w = NULL;
    const char *why = "Starting...", *said = NULL;
    int quit = 0, rc = 20, i, full = 1, drag = 0, dmx = 0, dmy = 0, up = 0, umx = 0, umy = 0;
    int busy = 1, retry = 0, retries = 0, have_picture = 0, fade = 0, next = -1, frames = 0, old_pulse = -1, old_fade = -1, old_theme = -1;
    ULONG t_last, t_fps, age = 0, cost = 0;
    struct Beat beat;

    (void)argc; (void)argv;
    memset(&beat, 0, sizeof(beat));
    if (((struct Library *)GfxBase)->lib_Version < 40) return 20;      /* WriteChunkyPixels */
    if (OpenDevice((STRPTR)"timer.device", UNIT_ECLOCK, (struct IORequest *)&treq, 0) != 0) return 20;
    TimerBase = (void *)treq.tr_node.io_Device;
    g_rnd = now();
    scr = LockPubScreen(NULL);
    if (!scr || !eng_init()) goto out;
    dri = GetScreenDrawInfo(scr);
    cmap = scr->ViewPort.ColorMap;
    check_rtg(scr);
    read_settings();
    {
        char v[48];
        if (GetVar((STRPTR)SNAPVAR, (STRPTR)v, sizeof(v), GVF_GLOBAL_ONLY) > 0 &&
            sscanf(v, "%ld %ld %ld %ld", &sx, &sy, &sw, &sh) == 4 &&
            (sx < 0 || sy < 0 || sw < 80 || sh < 60 || sx + sw > scr->Width || sy + sh > scr->Height))
            sx = -1;
    }
    if (set_random) { set_scene = (int)g_dice(NSCENES); if (set_mix) set_theme = (int)g_dice(NGTHEMES); }
    first_view();
    make_scene(&gal, set_scene, set_many);
    make_fade(fade_of, set_trails);
    take_pens(set_theme);
    build_menus();
    strcpy(title[0], TITLE);
    w = OpenWindowTags(NULL,
        WA_Title, (ULONG)title[0],
        WA_PubScreen, (ULONG)scr,
        sx >= 0 ? WA_Left : TAG_IGNORE, sx,
        sx >= 0 ? WA_Top : TAG_IGNORE, sy,
        sx >= 0 ? WA_Width : WA_InnerWidth, sx >= 0 ? sw : 320,
        sx >= 0 ? WA_Height : WA_InnerHeight, sx >= 0 ? sh : 220,
        WA_MinWidth, 100, WA_MinHeight, 70,
        WA_MaxWidth, -1, WA_MaxHeight, -1,
        WA_DragBar, TRUE, WA_DepthGadget, TRUE, WA_CloseGadget, TRUE,
        WA_SizeGadget, TRUE, WA_SizeBBottom, TRUE,
        WA_SimpleRefresh, TRUE,
        WA_GimmeZeroZero, TRUE,         /* what is drawn stays inside the borders, whatever the size */
        WA_IDCMP, IDCMP_CLOSEWINDOW | IDCMP_NEWSIZE | IDCMP_REFRESHWINDOW | IDCMP_MENUPICK |
                  IDCMP_MOUSEBUTTONS | IDCMP_VANILLAKEY | IDCMP_RAWKEY,
        TAG_DONE);
    if (!w || !dri) goto out;
    if ((vi = GetVisualInfo(scr, TAG_DONE)) != NULL && (strip = CreateMenus(menus, TAG_DONE)) != NULL) {
        if (LayoutMenus(strip, vi, GTMN_NewLookMenus, TRUE, TAG_DONE)) SetMenuStrip(w, strip);
        else { FreeMenus(strip); strip = NULL; }
    }
    settle(w, 0);
    if (dri->dri_Resolution.X && dri->dri_Resolution.Y) { asp_x = dri->dri_Resolution.X; asp_y = dri->dri_Resolution.Y; }
    SetFont(w->RPort, dri->dri_Font);
    old_pri = SetTaskPri(FindTask(NULL), -1);           /* the music comes first */
    rc = 0;
    t_last = t_fps = t_start = now();

    while (!quit) {
        struct IntuiMessage *im;
        UWORD bass[8];
        ULONG dt;
        int n, pick = -1;               /* a scene to go to */
        while ((im = (struct IntuiMessage *)GetMsg(w->UserPort)) != NULL) {
            ULONG class = im->Class;
            UWORD code = im->Code, qual = im->Qualifier;
            int mx = w->GZZMouseX, my = w->GZZMouseY;
            ReplyMsg((struct Message *)im);
            if (class == IDCMP_CLOSEWINDOW) quit = 1;
            if (class == IDCMP_MENUPICK) {
                while (code != MENUNULL && strip) {
                    struct MenuItem *it = ItemAddress(strip, code);
                    int id;
                    if (!it) break;
                    id = (int)(ULONG)GTMENUITEM_USERDATA(it);
                    code = it->NextSelect;
                    if (id == ID_SNAP) snapshot(w);
                    else if (id == ID_QUIT) quit = 1;
                    else if (id == ID_RANDOM) { set_random = !set_random; if (set_random) pick = (int)g_dice(NSCENES); }
                    else if (id == ID_NEXT) pick = (set_scene + 1) % NSCENES;
                    else if (id == ID_AGAIN) pick = set_scene;
                    else if (id == ID_TURN) set_turn = !set_turn;
                    else if (id == ID_PAUSE) paused = !paused;
                    else if (id == ID_IN) zoom_by(13);
                    else if (id == ID_OUT) zoom_by(20);
                    else if (id == ID_RESET) first_view();
                    else if (id == ID_MIX) set_mix = !set_mix;
                    else if (id >= ID_SCENE && id < ID_SCENE + NSCENES) { set_random = 0; pick = id - ID_SCENE; }
                    else if (id >= ID_THEME && id < ID_THEME + NGTHEMES) { set_theme = id - ID_THEME; set_mix = 0; take_pens(set_theme); }
                    else if (id >= ID_MASS && id < ID_MASS + 3) set_mass = id - ID_MASS;
                    else if (id >= ID_TRAILS && id < ID_TRAILS + 3) { set_trails = id - ID_TRAILS; make_fade(fade_of, set_trails); }
                    else if (id >= ID_MANY && id < ID_MANY + 3) { set_many = id - ID_MANY; pick = set_scene; }
                    else if (id >= ID_SPEED && id < ID_SPEED + 3) set_speed = id - ID_SPEED;
                    else if (id >= ID_BEAT && id < ID_BEAT + 3) set_beat = id - ID_BEAT;
                    else continue;
                    if (id > ID_QUIT) settle(w, id != ID_PAUSE);
                }
            }
            if (class == IDCMP_MOUSEBUTTONS) {
                if (code == SELECTDOWN) {
                    drag = qual & (IEQUALIFIER_LSHIFT | IEQUALIFIER_RSHIFT) ? 2 : 1;
                    dmx = mx;
                    dmy = my;
                } else if (code == SELECTUP) {
                    if (drag == 1) { up = 1; umx = mx; umy = my; }      /* thrown, when the DSP has done its step */
                    drag = 0;
                }
            }
            if (class == IDCMP_RAWKEY) {
                if (code == 0x7a) zoom_by(14);                          /* the wheel (NewMouse) */
                if (code == 0x7b) zoom_by(18);
                if (code == CURSORUP) view.tilt -= 700;
                if (code == CURSORDOWN) view.tilt += 700;
                if (code == CURSORLEFT) view.yaw += 1000;
                if (code == CURSORRIGHT) view.yaw -= 1000;
            }
            if (class == IDCMP_VANILLAKEY) {
                if (code == '+' || code == '=') zoom_by(14);
                if (code == '-') zoom_by(18);
                if (code == ' ') pick = (set_scene + 1) % NSCENES;
                if (code == 27) quit = 1;
            }
            if (class == IDCMP_NEWSIZE) full = 1;
            if (class == IDCMP_REFRESHWINDOW) { BeginRefresh(w); EndRefresh(w, TRUE); full = 1; }
        }
        if (SetSignal(0, 0) & SIGBREAKF_CTRL_C) quit = 1;
        if (quit) break;
        if (pw != w->GZZWidth || ph != w->GZZHeight) have_picture = 0;
        pw = w->GZZWidth;
        ph = w->GZZHeight;
        if (drag == 2) {                /* turned along */
            view.yaw -= (ULONG)(w->GZZMouseX - dmx) * 90;
            view.tilt -= (ULONG)(w->GZZMouseY - dmy) * 90;
            dmx = w->GZZMouseX;
            dmy = w->GZZMouseY;
        }

        /* AmiWave: the music, and whether it wants the DSP */
        n = ask_amiwave(dev_open, bass);
        for (i = 0; i < n; i++) if (beat_feed(&beat, bass[i])) punch = 256 << 8;
        dt = since(t_last);
        t_last = now();
        if (dt > 2000) dt = 2000;
        if (!aw_playing) {
            beat.level -= beat.level / 8;
            beat.pulse = beat.pulse * 7 / 8;
        }
        if (aw_wants) {
            if (dev_open) {
                dsp_close();
                ask_amiwave(0, bass);           /* at once: the player is waiting for it */
                pending = 0;
            }
            why = "AmiWave is using the DSP";
            retry = 25;
            retries = 0;
            busy = 1;
        } else if (!running && busy && --retry <= 0) {
            const char *e;
            ask_amiwave(1, bass);               /* first say so, then take it: so the player waits for us */
            if (!aw_wants) {
                e = dsp_open(&busy);
                if (e) { why = e; ask_amiwave(0, bass); }
                else { retries = 0; pending = 0; busy_t = 0; busy_since = t_start = now(); }
                /* AmiWave's visualiser lets go of the DSP as soon as it hears of us */
                retry = ++retries < 20 ? 10 : 100;
            }
        }

        punch -= punch / 64 * (LONG)(dt > 1500 ? 1500 : dt) / 32;
        if (punch < 0) punch = 0;
        if (set_turn && drag != 2) view.yaw += dt * (ULONG)(3 + (beat.pulse << set_beat) / 64) / 32;
        if (running && !paused) age += dt;

        /* random: another one when this has been seen, on a beat if there are any */
        if (set_random && pick < 0 && next < 0 && !drag && !paused && age > 450000 && (!aw_playing || beat.since < 3 || age > 600000)) {
            pick = (int)g_dice(NSCENES - 1);
            if (pick >= set_scene) pick++;
        }
        if (pick >= 0) next = pick;
        /* dark, the next, light */
        if (next >= 0) { fade -= (int)dt / 20; if (fade < 0) fade = 0; }
        else if (fade < 256 && running) { fade += (int)dt / 20; if (fade > 256) fade = 256; }

        /* the next step, and while the DSP does it, the picture of the one it has done */
        if (running && pw >= 16 && ph >= 16 && pw <= 4000 && ph <= 4000) {
            int got = pending ? eng_poll() : 0, shown = -1;
            ULONG wait = cost * 5 / 2;          /* never more than some 40 % of the 68k */
            LONG middle = job_middle;
            if (got < 0) {
                dsp_close();
                pending = 0;
                busy = 1;
                retry = 50;
                why = "the DSP stopped, trying again";
            }
            if (wait < 380) wait = 380;         /* up to 25 a second */
            if (running && (got > 0 || !pending) && since(t_start) >= wait) {
                ULONG t = since(t_start);
                t_start = now();
                if (got > 0) { shown = half; half ^= 1; }
                pending = 0;
                /* the stars are ours now: changes */
                if (next >= 0 && fade <= 0) {
                    set_scene = next;
                    next = -1;
                    age = 0;
                    if (set_mix) { set_theme = (set_theme + 1 + (int)g_dice(NGTHEMES - 1)) % NGTHEMES; take_pens(set_theme); }
                    first_view();
                    make_scene(&gal, set_scene, set_many);
                    stars_ours = 1;
                    up = 0;
                    shown = -1;
                    if (sky) memset(sky, 0, sky_mod * sky_h);
                    if (pix4) memset(pix4, 0, sky_mod * sky_h * 4);
                    if (pix1) memset(pix1, lut1[0], sky_mod * sky_h);
                    settle(w, 0);
                    t_start = now();
                }
                if (up) {
                    LONG px = a_pixel(&view, pw, ph, asp_x, asp_y), p[3], v[3];
                    from_view(&view, (dmx - pw / 2) * px / asp_y * asp_x, (dmy - ph / 2) * px, p);
                    from_view(&view, (umx - dmx) * px / asp_y * asp_x, (umy - dmy) * px, v);
                    CacheClearE((APTR)gal.star, NMAX * 24, CACRF_ClearD);
                    throw_star(&gal, p, v, throw_mass[set_mass]);
                    stars_ours = 1;
                    up = 0;
                }
                if (t > 2000) t = 400;
                if (t < 300) t = 300;
                step += ((LONG)t - (LONG)step) / 4;
                eng_start((LONG)step, 4096 + (set_beat == 2 ? punch / 64 : set_beat ? punch / 128 : punch / 320));
            }
            if (shown >= 0) {
                ULONG t0 = now();
                if (!make_sky()) { why = "out of memory"; rc = 20; break; }
                if (rtg && (beat.pulse != old_pulse || fade != old_fade || set_theme != old_theme)) {
                    old_pulse = beat.pulse; old_fade = fade; old_theme = set_theme;
                    for (i = 0; i < 256; i++) lut4[i] = gcolour(set_theme, i, (int)beat.pulse << (set_beat == 2), fade);
                }
                draw_stars(sky, pw, ph, sky_mod, gout[shown], &gal, set_theme == BY_SPEED, middle, (int)beat.pulse);
                if (drag == 1) draw_throw(dmx, dmy, w->GZZMouseX, w->GZZMouseY);
                show_stars(sky, pw, ph, sky_mod, fade_of, lut4, pix4, sky_mod, lut1, pix1);
                blit(w);
                cost = (cost * 3 + since(t0)) / 4;
                have_picture = 1;
                full = 0;
                frames++;
            }
        }
        else if (!running) up = 0;
        if (full && have_picture && sky && sky_w == pw && sky_h == ph) blit(w);
        if (!have_picture && (full || why != said) && !running) {
            say(w, dri->dri_Pens, why);
            said = why;
        }
        full = 0;

        if (since(t_fps) >= 10000) {            /* the title, once a second */
            char *s = title[tsel ^ 1];
            ULONG t = since(t_fps);
            const char *name = scene_of[set_scene].name;
            t_fps = now();
            if (running) sprintf(s, TITLE ": %s, %d stars, %s", name, gal.n, paused ? "paused" : "");
            if (running && !paused) sprintf(s + strlen(s), "%ld/s", (long)((frames * 10000L + t / 2) / t));
            if (!running) sprintf(s, TITLE ": %s", why);
            eng_meter(name);
            frames = 0;
            if (strcmp(s, title[tsel])) { tsel ^= 1; SetWindowTitles(w, (STRPTR)s, (STRPTR)-1); }
        }
        Delay(1);
    }
    SetTaskPri(FindTask(NULL), old_pri);

out:
    eng_exit();
    drop_sky();
    leave_amiwave();
    if (strip) { ClearMenuStrip(w); FreeMenus(strip); }
    if (vi) FreeVisualInfo(vi);
    if (w) CloseWindow(w);
    drop_pens();
    if (CyberGfxBase) CloseLibrary(CyberGfxBase);
    if (dri) FreeScreenDrawInfo(scr, dri);
    if (scr) UnlockPubScreen(NULL, scr);
    CloseDevice((struct IORequest *)&treq);
    (void)version;
    return rc;
}

AW_MAIN(real_main)
