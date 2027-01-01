/*
 * ALoadColour - Executive's ALoad (the MUI one) with its graph in colours:
 * the system load average, or the CPU usage now, from green at the bottom
 * through yellow and orange to red, as AmiWave's DSP Monitor draws it.
 *
 * The figures are Executive's, by its SysInfo.library (Petri Nordlund; the
 * interface is public domain). Needs Executive running and MUI 3 or later.
 * Takes ALoad's options, as tooltypes or in a Shell: UPDATE, SCROLL, SCALE,
 * SCALESTEP, CURRENT, CLOCK, STAYFRONT, LABEL, BACKDROP, NOSIZEGADGET; and
 * NOPERCENT, without the CPU usage in figures at the bottom.
 *
 * MUI and SysInfo.library are called by their offsets, so this builds
 * without their developer files.
 */
#include <exec/types.h>
#include <exec/memory.h>
#include <exec/execbase.h>
#include <devices/timer.h>
#include <dos/dos.h>
#include <dos/var.h>
#include <intuition/intuition.h>
#include <intuition/screens.h>
#include <intuition/classes.h>
#include <intuition/classusr.h>
#include <libraries/gadtools.h>
#include <graphics/gfxmacros.h>
#include <graphics/gfxbase.h>
#include <graphics/layers.h>
#include <workbench/startup.h>
#include <workbench/workbench.h>
#include <proto/exec.h>
#include <proto/dos.h>
#include <proto/intuition.h>
#include <proto/graphics.h>
#include <string.h>
#include <stdlib.h>
#include <stdio.h>
#include "awversion.h"
#include "aloadgraph.h"

static const char version[] __attribute__((used)) = AW_VERSTAG("ALoadColour") " part of AmiWave";

/* libnix: at least this much stack, whoever starts it (MUI wants plenty) */
unsigned long __stack = 32768;

#define SAVEVAR "AmiWave/ALoadColour"

/* ---- library calls by offset ------------------------------------------ */

static struct Library *MUIMasterBase, *SysInfoBase, *CyberGfxBase, *IconBase;

static ULONG lib(struct Library *base, int off, ULONG vd0, ULONG vd1, ULONG vd2,
                 const void *va0, const void *va1, const void *va2, const void *va3)
{
    register ULONG d0 __asm("d0") = vd0;
    register ULONG d1 __asm("d1") = vd1;
    register ULONG d2 __asm("d2") = vd2;
    register const void *a0 __asm("a0") = va0;
    register const void *a1 __asm("a1") = va1;
    register const void *a2 __asm("a2") = va2;
    register const void *a3 __asm("a3") = va3;
    register struct Library *a6 __asm("a6") = base;
    register ULONG (*fn)(void) __asm("a4") = (ULONG (*)(void))((char *)base - off);
    __asm volatile ("jsr %7@" : "+r"(d0), "+r"(d1), "+r"(a0), "+r"(a1)
                    : "r"(d2), "r"(a2), "r"(a3), "a"(fn), "r"(a6) : "cc", "memory");
    return d0;
}

#define MUI_NewObjectA(cl, tags)     ((Object *)lib(MUIMasterBase, 30, 0, 0, 0, cl, tags, 0, 0))
#define MUI_DisposeObject(o)         lib(MUIMasterBase, 36, 0, 0, 0, o, 0, 0, 0)
#define MUI_RequestA(app, win, title, gad, fmt) \
    lib(MUIMasterBase, 42, (ULONG)(app), (ULONG)(win), 0, title, gad, fmt, 0)
#define MUI_Redraw(o, flags)         lib(MUIMasterBase, 102, flags, 0, 0, o, 0, 0, 0)
#define MUI_CreateCustomClass(super, size, fn) \
    ((struct CustomClass *)lib(MUIMasterBase, 108, size, 0, 0, 0, super, 0, fn))
#define MUI_DeleteCustomClass(c)     lib(MUIMasterBase, 114, 0, 0, 0, c, 0, 0, 0)
#define MUI_MakeObjectA(type, par)   ((Object *)lib(MUIMasterBase, 120, type, 0, 0, par, 0, 0, 0))

#define InitSysInfo()                ((struct SysInfo *)lib(SysInfoBase, 30, 0, 0, 0, 0, 0, 0, 0))
#define FreeSysInfo(si)              lib(SysInfoBase, 36, 0, 0, 0, si, 0, 0, 0)
#define GetLoadAverage(si, la)       lib(SysInfoBase, 42, 0, 0, 0, si, la, 0, 0)
#define AddNotify(si, fl, lim)       ((struct SI_Notify *)lib(SysInfoBase, 78, fl, lim, 0, si, 0, 0, 0))
#define RemoveNotify(si, n)          lib(SysInfoBase, 84, 0, 0, 0, si, n, 0, 0)
#define GetCpuUsage(si, cu)          lib(SysInfoBase, 90, 0, 0, 0, si, cu, 0, 0)

#define GetDiskObject(name)          ((struct DiskObject *)lib(IconBase, 78, 0, 0, 0, name, 0, 0, 0))
#define FreeDiskObject(d)            lib(IconBase, 90, 0, 0, 0, d, 0, 0, 0)

/* ---- SysInfo.library 2 (libraries/SysInfo.h) --------------------------- */

struct SysInfo {
    LONG  err;
    UWORD loadavg_type, loadavg_time1, loadavg_time2, loadavg_time3, fscale;
    WORD  GetPpid_implemented, GetPgrp_implemented;
    UWORD which_implemented;
    WORD  nicemin, nicemax;
    WORD  notify_sig_implemented, notify_msg_implemented;
    UWORD cpu_usage_implemented, task_cpu_usage_implemented;
    LONG  reserved[8];
};
struct SI_LoadAverage { ULONG load1, load2, load3; LONG reserved[3]; };
struct SI_Notify { struct MsgPort *notify_port; WORD signal; LONG reserved[2]; };
struct SI_CpuUsage {
    ULONG total_used_cputime, total_elapsed_time;
    ULONG used_cputime_lastsec, used_cputime_lastsec_hz;
    ULONG more[32];                         /* the rest isn't used here (and room to spare) */
};
static struct SysInfo *si;
#define LOADAVG_FIXEDPNT 1
#define CPU_USAGEF_LASTSEC_IMPLEMENTED 2

/* ---- MUI (libraries/mui.h) --------------------------------------------- */

#define MUI(x) (0x80420000UL | (x))
#define MUIA_Application_Author         MUI(0x4842)
#define MUIA_Application_Base           MUI(0xe07a)
#define MUIA_Application_Copyright      MUI(0xef4d)
#define MUIA_Application_Description    MUI(0x1fc6)
#define MUIA_Application_DiskObject     MUI(0x35cb)
#define MUIA_Application_Menustrip      MUI(0x52d9)
#define MUIA_Application_Title          MUI(0x81b8)
#define MUIA_Application_Version        MUI(0xb33f)
#define MUIA_Application_Window         MUI(0xbfe0)
#define MUIM_Application_AboutMUI       MUI(0xd21d)
#define MUIM_Application_NewInput       MUI(0x3ba6)
#define MUIM_Application_OpenConfigWindow MUI(0x99ba)
#define MUIM_Application_ReturnID       MUI(0x76ef)
#define MUIA_Window_Backdrop            MUI(0xc0bb)
#define MUIA_Window_CloseRequest        MUI(0xe86e)
#define MUIA_Window_ID                  MUI(0x01bd)
#define MUIA_Window_Open                MUI(0x8aa0)
#define MUIA_Window_RootObject          MUI(0xcba5)
#define MUIA_Window_SizeGadget          MUI(0xe33d)
#define MUIA_Window_Title               MUI(0xad3d)
#define MUIA_Window_Window              MUI(0x6a42)
#define MUIA_Group_Child                MUI(0x26e6)
#define MUIA_Menuitem_Checked           MUI(0x562a)
#define MUIA_Frame                      MUI(0xac64)
#define MUIA_FillArea                   MUI(0x94a3)
#define MUIA_InnerLeft                  MUI(0x28f8)
#define MUIA_InnerTop                   MUI(0x1eb6)
#define MUIA_InnerRight                 MUI(0x97ff)
#define MUIA_InnerBottom                MUI(0xf2c0)
#define MUIM_Notify                     MUI(0xc9cb)
#define MUIM_FindUData                  MUI(0xc196)
#define MUIM_AskMinMax                  MUI(0x3874)
#define MUIM_Setup                      MUI(0x8354)
#define MUIM_Cleanup                    MUI(0xd985)
#define MUIM_Draw                       MUI(0x6f3f)
#define MUIV_EveryTime                  0x49893131UL
#define MUIV_Frame_ReadList             5
#define MUIO_MenustripNM                13
#define MUI_MAXMAX                      10000
#define MADF_DRAWOBJECT                 1
#define MADF_DRAWUPDATE                 2
#define ID_QUIT                         0xffffffffUL

struct CustomClass { APTR user; struct Library *bases[4]; struct IClass *super, *cl; };
struct MinMax { WORD MinWidth, MinHeight, MaxWidth, MaxHeight, DefWidth, DefHeight; };
struct RenderInfo {
    Object *win; struct Screen *scr; struct DrawInfo *dri; UWORD *pens;
    struct Window *window; struct RastPort *rp;
};
/* an Area object as its subclasses may see it */
struct Area {
    LONG notify[7];
    struct RenderInfo *ri;
    APTR background;
    struct TextFont *font;
    struct MinMax mm;
    WORD left, top, width, height;
    BYTE addleft, addtop, subwidth, subheight;
};

/* a method: a class's dispatcher is its hook's entry (h_Entry) */
static ULONG call_class(struct IClass *c, Object *obj, void *msg)
{
    register ULONG d0 __asm("d0");
    register struct IClass *a0 __asm("a0") = c;
    register void *a1 __asm("a1") = msg;
    register Object *a2 __asm("a2") = obj;
    register ULONG (*fn)() __asm("a3") = (ULONG (*)())c->cl_Dispatcher.h_Entry;
    __asm volatile ("jsr %4@" : "=r"(d0), "+r"(a0), "+r"(a1) : "r"(a2), "a"(fn) : "d1", "cc", "memory");
    return d0;
}
#define DO(obj, ...) ({ ULONG m_[] = { __VA_ARGS__ }; call_class(OCLASS(obj), (Object *)(obj), m_); })

static void set(Object *o, ULONG attr, ULONG val)
{
    struct TagItem t[2];
    t[0].ti_Tag = attr; t[0].ti_Data = val;
    t[1].ti_Tag = TAG_DONE; t[1].ti_Data = 0;
    DO(o, OM_SET, (ULONG)t, 0);
}

static ULONG get(Object *o, ULONG attr)
{
    ULONG v = 0;
    DO(o, OM_GET, attr, (ULONG)&v);
    return v;
}

/* ---- options ----------------------------------------------------------- */

static int opt_update = 1, opt_clock, opt_front, opt_backdrop, opt_nosize, opt_percent = 1;
static char opt_label[64] = "ALoad";

/* "WORD" or "WORD=value": the value, "" when it has none, NULL: not this */
static const char *option(const char *s, const char *word)
{
    while (*word) {
        char c = *s;
        if (c >= 'a' && c <= 'z') c -= 32;
        if (c != *word) return NULL;
        s++; word++;
    }
    return *s == '=' ? s + 1 : *s ? NULL : s;
}

static int within(const char *v, int lo, int hi)
{
    int n = atoi(v);
    return n < lo ? lo : n > hi ? hi : n;
}

static int parse_option(const char *s)
{
    const char *v;
    if ((v = option(s, "UPDATE")) || (v = option(s, "UD"))) opt_update = within(v, 1, 3600);
    else if ((v = option(s, "SCROLL")) || (v = option(s, "SCR"))) opt_scroll = within(v, 0, HIST);
    else if ((v = option(s, "SCALE")) || (v = option(s, "SCA"))) opt_scale = within(v, 1, 64);
    else if ((v = option(s, "SCALESTEP")) || (v = option(s, "SCS"))) opt_step = within(v, 1, 64);
    else if ((v = option(s, "LABEL")) || (v = option(s, "LB"))) {
        strncpy(opt_label, v, sizeof(opt_label) - 1);
    }
    else if (option(s, "CURRENT") || option(s, "C")) opt_cpu = 1;
    else if (option(s, "LOAD")) opt_cpu = 0;
    else if (option(s, "CLOCK")) opt_clock = 1;
    else if (option(s, "STAYFRONT")) opt_front = 1;
    else if (option(s, "BACKDROP") || option(s, "BACK")) opt_backdrop = 1;
    else if (option(s, "NOSIZEGADGET")) opt_nosize = 1;
    else if (option(s, "NOPERCENT")) opt_percent = 0;
    else if (option(s, "PERCENT")) opt_percent = 1;
    else return 0;
    return 1;
}

/* what Save settings kept: options with spaces between */
static void load_settings(void)
{
    char v[128], *p = v, *q;
    if (GetVar((STRPTR)SAVEVAR, (STRPTR)v, sizeof(v), GVF_GLOBAL_ONLY) <= 0) return;
    while (*p) {
        for (q = p; *q > ' '; q++) ;
        if (*q) *q++ = 0;
        parse_option(p);
        p = q;
    }
}

static void save_settings(void)
{
    char v[128];
    sprintf(v, "UPDATE=%d SCROLL=%d SCALE=%d SCALESTEP=%d%s%s%s%s", opt_update, opt_scroll, opt_scale, opt_step,
            opt_cpu ? " CURRENT" : "", opt_clock ? " CLOCK" : "", opt_front ? " STAYFRONT" : "",
            opt_percent ? "" : " NOPERCENT");
    SetVar((STRPTR)SAVEVAR, (STRPTR)v, strlen(v), GVF_GLOBAL_ONLY | GVF_SAVE_VAR);
}

/* ---- drawing ----------------------------------------------------------- */

#define NRAMP 12
static struct ColorMap *cmap;
static LONG ramp[NRAMP], ground = -1, grid = -1, white = -1, black = -1;
static int have_pens, rtg, graph_w;
static ULONG *pix;
static ULONG pix_size;

static LONG get_pen(ULONG rgb)
{
    return ObtainBestPen(cmap, ((rgb >> 16) & 255) * 0x01010101UL, ((rgb >> 8) & 255) * 0x01010101UL,
                         (rgb & 255) * 0x01010101UL, OBP_Precision, PRECISION_IMAGE, TAG_DONE);
}

static ULONG bitmap_attr(struct BitMap *bm, ULONG attr)
{
    return lib(CyberGfxBase, 96, attr, 0, 0, bm, 0, 0, 0);
}

static void write_pixels(APTR src, ULONG mod, struct RastPort *rp, ULONG dx, ULONG dy, ULONG w, ULONG h)
{
    register ULONG d0 __asm("d0") = 0;
    register ULONG d1 __asm("d1") = 0;
    register ULONG d2 __asm("d2") = mod;
    register ULONG d3 __asm("d3") = dx;
    register ULONG d4 __asm("d4") = dy;
    register ULONG d5 __asm("d5") = w;
    register ULONG d6 __asm("d6") = h;
    register ULONG d7 __asm("d7") = 2;          /* RECTFMT_ARGB */
    register APTR a0 __asm("a0") = src;
    register struct RastPort *a1 __asm("a1") = rp;
    register struct Library *a6 __asm("a6") = CyberGfxBase;
    __asm volatile ("jsr a6@(-126:W)"
                    : "+r"(d0), "+r"(d1), "+r"(a0), "+r"(a1)
                    : "r"(d2), "r"(d3), "r"(d4), "r"(d5), "r"(d6), "r"(d7), "r"(a6)
                    : "cc", "memory");
}

static void graph_setup(struct Screen *scr)
{
    struct BitMap *bm = scr->RastPort.BitMap;
    int i;
    rtg = CyberGfxBase && bitmap_attr(bm, 0x80000007UL) && bitmap_attr(bm, 0x80000003UL) >= 15;
    have_pens = 0;
    cmap = scr->ViewPort.ColorMap;
    if (((struct Library *)GfxBase)->lib_Version < 39 || !cmap) return;
    have_pens = 1;
    for (i = 0; i < NRAMP; i++) if ((ramp[i] = get_pen(ramp_rgb(i * 4096 / (NRAMP - 1)))) < 0) have_pens = 0;
    if ((ground = get_pen(0x101428)) < 0) have_pens = 0;
    if ((grid = get_pen(0x303860)) < 0) have_pens = 0;
    white = get_pen(0xffffff);
    black = get_pen(0x000000);
}

static void graph_cleanup(void)
{
    int i;
    if (((struct Library *)GfxBase)->lib_Version < 39 || !cmap) return;
    for (i = 0; i < NRAMP; i++) if (ramp[i] >= 0) ReleasePen(cmap, ramp[i]);
    if (ground >= 0) ReleasePen(cmap, ground);
    if (grid >= 0) ReleasePen(cmap, grid);
    if (white >= 0) ReleasePen(cmap, white);
    if (black >= 0) ReleasePen(cmap, black);
    white = black = -1;
    cmap = NULL;
}

static void graph_draw(struct RastPort *rp, UWORD *pens, int x0, int y0, int w, int h)
{
    int x, q, d, divs, every, top;
    graph_w = w;
    if (w <= 0 || h <= 0) return;
    if (rtg) {
        ULONG need = (ULONG)w * h * 4;
        if (need > pix_size) {
            if (pix) FreeVec(pix);
            pix = AllocVec(need, MEMF_ANY);
            pix_size = pix ? need : 0;
        }
        if (pix) {
            graph_pixels(pix, w, h);
            write_pixels(pix, w * 4, rp, x0, y0, w, h);
            return;
        }
    }
    /* with pens: the ground above each column, then the columns band by
       band, so each pen is set once; nothing is drawn twice but the lines */
    top = graph_top(w, &divs);
    SetDrMd(rp, JAM1);
    SetAPen(rp, have_pens ? (ULONG)ground : pens[BACKGROUNDPEN]);
    if (used < w) RectFill(rp, x0 + used, y0, x0 + w - 1, y0 + h - 1);
    for (x = 0; x < used; x++) {
        int r = rows(column(x), top, h);
        if (r < h) RectFill(rp, x0 + x, y0, x0 + x, y0 + h - 1 - r);
    }
    for (q = 0; q < NRAMP; q++) {
        int lo = h * q / NRAMP, hi = h * (q + 1) / NRAMP;
        if (hi <= lo) continue;
        SetAPen(rp, have_pens ? (ULONG)ramp[q] : pens[FILLPEN]);
        for (x = 0; x < used; x++) {
            int r = rows(column(x), top, h);
            if (r > lo) RectFill(rp, x0 + x, y0 + h - (r < hi ? r : hi), x0 + x, y0 + h - 1 - lo);
        }
    }
    SetAPen(rp, have_pens ? (ULONG)grid : pens[SHADOWPEN]);
    every = line_every(divs, h);
    for (d = every; d < divs; d += every) {
        int y = y0 + line_row(d, divs, h);
        RectFill(rp, x0, y, x0 + w - 1, y);
    }
}

/* the CPU usage in figures, in the middle at the bottom: white, with a thin
   dark edge for where the graph is yellow behind it */
static void percent_draw(struct RastPort *rp, UWORD *pens, struct TextFont *font, int x0, int y0, int w, int h)
{
    static const BYTE edge[8][2] = { { -1, 0 }, { 1, 0 }, { 0, -1 }, { 0, 1 }, { -1, -1 }, { 1, -1 }, { -1, 1 }, { 1, 1 } };
    char t[16];
    int i, x, y, n, tw;
    if (!opt_percent || !hcount || !(si->cpu_usage_implemented & CPU_USAGEF_LASTSEC_IMPLEMENTED)) return;
    sprintf(t, "CPU %d%%", (hist[1][(hpos + HIST - 1) % HIST] * 100 + FULL / 2) / FULL);
    n = strlen(t);
    if (font) SetFont(rp, font);
    SetSoftStyle(rp, FS_NORMAL, 0xff);
    tw = TextLength(rp, (STRPTR)t, n);
    if (tw + 4 > w) {                   /* narrow: the figure alone */
        memmove(t, t + 4, n - 3);
        n -= 4;
        tw = TextLength(rp, (STRPTR)t, n);
    }
    if (tw + 4 > w || rp->TxHeight + 3 > h) return;
    x = x0 + (w - tw) / 2;
    y = y0 + h - 2 - rp->TxHeight + rp->TxBaseline;
    SetDrMd(rp, JAM1);
    SetAPen(rp, black >= 0 ? (ULONG)black : pens[SHADOWPEN]);
    for (i = 0; i < 8; i++) {
        Move(rp, x + edge[i][0], y + edge[i][1]);
        Text(rp, (STRPTR)t, n);
    }
    SetAPen(rp, white >= 0 ? (ULONG)white : pens[SHINEPEN]);
    Move(rp, x, y);
    Text(rp, (STRPTR)t, n);
}

/* ---- the graph's MUI class --------------------------------------------- */

ULONG aload_dispatch(struct IClass *cl, Object *obj, ULONG *msg) __asm("aload_dispatch");
extern void aload_entry(void) __asm("aload_entry");

/* MUI calls with A0 class, A2 object, A1 message */
__asm(".text\n"
      "	.even\n"
      "aload_entry:\n"
      "	movel a1,sp@-\n"
      "	movel a2,sp@-\n"
      "	movel a0,sp@-\n"
      "	jsr aload_dispatch\n"
      "	lea sp@(12),sp\n"
      "	rts\n");

__attribute__((used)) ULONG aload_dispatch(struct IClass *cl, Object *obj, ULONG *msg)
{
    struct Area *a = (struct Area *)obj;
    ULONG r;
    switch (msg[0]) {
    case MUIM_Setup:
        r = call_class(cl->cl_Super, obj, msg);
        if (r) graph_setup(a->ri->scr);
        return r;
    case MUIM_Cleanup:
        graph_cleanup();
        break;
    case MUIM_AskMinMax: {
        struct MinMax *mm;
        call_class(cl->cl_Super, obj, msg);
        mm = (struct MinMax *)msg[1];
        mm->MinWidth += 16;   mm->MinHeight += 8;
        mm->DefWidth += 160;  mm->DefHeight += 90;
        mm->MaxWidth += MUI_MAXMAX; mm->MaxHeight += MUI_MAXMAX;
        return 0;
    }
    case MUIM_Draw:
        call_class(cl->cl_Super, obj, msg);
        if (msg[1] & (MADF_DRAWOBJECT | MADF_DRAWUPDATE)) {
            int x = a->left + a->addleft, y = a->top + a->addtop, w = a->width - a->subwidth, h = a->height - a->subheight;
            graph_draw(a->ri->rp, a->ri->dri->dri_Pens, x, y, w, h);
            percent_draw(a->ri->rp, a->ri->dri->dri_Pens, a->font, x, y, w, h);
        }
        return 0;
    }
    return call_class(cl->cl_Super, obj, msg);
}

/* ---- the menus --------------------------------------------------------- */

enum { M_NEW = 1, M_PERCENT, M_SAVE, M_ABOUT, M_ABOUTMUI, M_CLOCK, M_FRONT, M_MUIPREFS,
       M_LOAD, M_CPU, M_UPDATE = 1000, M_SCROLL = 5000, M_SCALE = 9000 };

#define ITEM(t, k, id)   { NM_ITEM, (STRPTR)(t), (STRPTR)(k), 0, 0, (APTR)(id) }
#define BAR              { NM_ITEM, NM_BARLABEL, 0, 0, 0, 0 }
#define PICK(t, n, id)   { NM_SUB, (STRPTR)(t), 0, CHECKIT, ~(1L << (n)), (APTR)(id) }
#define SWITCH(t, k, id) { NM_ITEM, (STRPTR)(t), (STRPTR)(k), CHECKIT | MENUTOGGLE, 0, (APTR)(id) }

static struct NewMenu menus[] = {
    { NM_TITLE, (STRPTR)"Project", 0, 0, 0, 0 },
    ITEM("New", "N", M_NEW), BAR,
    ITEM("Save settings", "S", M_SAVE), BAR,
    ITEM("About...", "?", M_ABOUT), ITEM("About MUI...", 0, M_ABOUTMUI), BAR,
    ITEM("Quit", "Q", ID_QUIT),
    { NM_TITLE, (STRPTR)"Settings", 0, 0, 0, 0 },
    ITEM("Update (seconds)", 0, 0),
    PICK(" 1", 0, M_UPDATE + 1), PICK(" 2", 1, M_UPDATE + 2), PICK(" 3", 2, M_UPDATE + 3),
    PICK(" 5", 3, M_UPDATE + 5), PICK("10", 4, M_UPDATE + 10), PICK("20", 5, M_UPDATE + 20),
    PICK("30", 6, M_UPDATE + 30), PICK("60", 7, M_UPDATE + 60),
    ITEM("Scroll (pixels)", 0, 0),
    PICK("1/2", 0, M_SCROLL + 0), PICK(" 1", 1, M_SCROLL + 1), PICK(" 2", 2, M_SCROLL + 2),
    PICK(" 5", 3, M_SCROLL + 5), PICK("10", 4, M_SCROLL + 10), PICK("20", 5, M_SCROLL + 20),
    PICK("50", 6, M_SCROLL + 50),
    ITEM("Scale", 0, 0),
    PICK("1", 0, M_SCALE + 1), PICK("2", 1, M_SCALE + 2), PICK("3", 2, M_SCALE + 3), PICK("4", 3, M_SCALE + 4),
    PICK("5", 4, M_SCALE + 5), PICK("6", 5, M_SCALE + 6), PICK("7", 6, M_SCALE + 7), PICK("8", 7, M_SCALE + 8),
    ITEM("Type", 0, 0),
    PICK("Load average", 0, M_LOAD), PICK("Current CPU usage", 1, M_CPU), BAR,
    SWITCH("CPU % at the bottom", "P", M_PERCENT), SWITCH("Clock", "K", M_CLOCK), SWITCH("Stay front", "F", M_FRONT), BAR,
    ITEM("MUI settings...", 0, M_MUIPREFS),
    { NM_END, 0, 0, 0, 0, 0 }
};

static void tick_menus(void)
{
    struct NewMenu *m;
    for (m = menus; m->nm_Type != NM_END; m++) {
        ULONG id = (ULONG)m->nm_UserData;
        if (id == (ULONG)(M_UPDATE + opt_update) || id == (ULONG)(M_SCROLL + opt_scroll) ||
            id == (ULONG)(M_SCALE + opt_scale) || id == (ULONG)(opt_cpu ? M_CPU : M_LOAD) ||
            (id == M_CLOCK && opt_clock) || (id == M_PERCENT && opt_percent) || (id == M_FRONT && opt_front))
            if (m->nm_Flags & CHECKIT) m->nm_Flags |= CHECKED;
    }
}

/* ---- the program ------------------------------------------------------- */

static Object *app, *win, *graph;

static void say(const char *text)
{
    struct EasyStruct es;
    es.es_StructSize = sizeof(es);
    es.es_Flags = 0;
    es.es_Title = (STRPTR)"ALoadColour";
    es.es_TextFormat = (STRPTR)text;
    es.es_GadgetFormat = (STRPTR)"OK";
    EasyRequestArgs(NULL, &es, NULL, NULL);
}

/* a second's figures, added up until opt_update of them are in */
static ULONG sum_cpu;
static int n_cpu;

static int measure(void)
{
    struct SI_LoadAverage la;
    struct SI_CpuUsage cu;
    int load = 0;
    memset(&cu, 0, sizeof(cu));
    if (si->cpu_usage_implemented & CPU_USAGEF_LASTSEC_IMPLEMENTED) GetCpuUsage(si, &cu);
    if (cu.used_cputime_lastsec_hz) {
        ULONG u = cu.used_cputime_lastsec, hz = cu.used_cputime_lastsec_hz;
        while (hz > 1000000UL) { hz >>= 1; u >>= 1; }   /* no overflow below */
        if (u > hz) u = hz;
        sum_cpu += u * FULL / hz;
    }
    if (++n_cpu < opt_update) return 0;
    if (si->loadavg_type == LOADAVG_FIXEDPNT && si->fscale) {
        memset(&la, 0, sizeof(la));
        GetLoadAverage(si, &la);
        load = la.load1 > 0xffffffUL ? VMAX : (int)(la.load1 * ONE / si->fscale);
    }
    add_sample(load, (int)(sum_cpu / n_cpu), graph_w ? graph_w : 160);
    sum_cpu = 0;
    n_cpu = 0;
    return 1;
}

static void new_title(void)
{
    static char t[2][80];
    static int which;
    static int shown = -1;
    struct DateStamp ds;
    int now = -2;
    if (opt_clock) {
        DateStamp(&ds);
        now = (int)ds.ds_Minute;
    }
    if (now == shown) return;
    shown = now;
    which ^= 1;
    if (opt_clock) sprintf(t[which], "%s - %d:%02d", opt_label, now / 60, now % 60);
    else strcpy(t[which], opt_label);
    set(win, MUIA_Window_Title, (ULONG)t[which]);
}

static Object *build(struct CustomClass *cc, Object *strip, struct DiskObject *icon)
{
    struct TagItem gt[] = {
        { MUIA_Frame, MUIV_Frame_ReadList }, { MUIA_FillArea, FALSE },
        { MUIA_InnerLeft, 0 }, { MUIA_InnerTop, 0 }, { MUIA_InnerRight, 0 }, { MUIA_InnerBottom, 0 },
        { TAG_DONE, 0 } };
    struct TagItem rt[] = { { MUIA_Group_Child, 0 }, { TAG_DONE, 0 } };
    struct TagItem wt[] = {
        { MUIA_Window_Title, (ULONG)opt_label },
        /* (the two types keep a place each: MUI saves it by this) */
        { MUIA_Window_ID, opt_cpu ? 0x41435055UL : 0x414c4f44UL },      /* ACPU, ALOD */
        { MUIA_Window_Backdrop, opt_backdrop }, { MUIA_Window_SizeGadget, !opt_nosize },
        { MUIA_Window_RootObject, 0 }, { TAG_DONE, 0 } };
    struct TagItem at[] = {
        { MUIA_Application_Title, (ULONG)"ALoadColour" }, { MUIA_Application_Version, (ULONG)version },
        { MUIA_Application_Author, (ULONG)"Darren Eveland" },
        { MUIA_Application_Copyright, (ULONG)"Part of AmiWave; after Petri Nordlund's ALoad" },
        { MUIA_Application_Description, (ULONG)"Executive's load average in colours" },
        { MUIA_Application_Base, (ULONG)"ALOADCOLOUR" },
        { strip ? MUIA_Application_Menustrip : TAG_IGNORE, (ULONG)strip },
        { icon ? MUIA_Application_DiskObject : TAG_IGNORE, (ULONG)icon },
        { MUIA_Application_Window, 0 }, { TAG_DONE, 0 } };
    Object *root;

    /* (MUI disposes of the children itself when a parent can't be made) */
    if (!(graph = (Object *)NewObjectA(cc->cl, NULL, gt))) return NULL;
    rt[0].ti_Data = (ULONG)graph;
    if (!(root = MUI_NewObjectA("Group.mui", rt))) return NULL;
    wt[4].ti_Data = (ULONG)root;
    if (!(win = MUI_NewObjectA("Window.mui", wt))) return NULL;
    at[8].ti_Data = (ULONG)win;
    return app = MUI_NewObjectA("Application.mui", at);
}

static void about(void)
{
    MUI_RequestA(app, win, "About ALoadColour", "*_OK",
                 "\033cALoadColour " AW_VERSION " (" AW_DATE ")\n\n"
                 "Executive's ALoad with its graph in colours.\n"
                 "Part of AmiWave, by Darren Eveland.\n\n"
                 "ALoad and Executive are by Petri Nordlund.");
}

static int menu(ULONG id)
{
    Object *o;
    if (id == ID_QUIT) return 1;
    if (id == M_NEW) { used = hcount = 0; sum_cpu = 0; n_cpu = 0; }
    else if (id == M_SAVE) save_settings();
    else if (id == M_ABOUT) about();
    else if (id == M_ABOUTMUI) DO(app, MUIM_Application_AboutMUI, (ULONG)win);
    else if (id == M_MUIPREFS) DO(app, MUIM_Application_OpenConfigWindow, 0, 0);
    else if (id == M_CLOCK || id == M_FRONT || id == M_PERCENT) {
        int *opt = id == M_CLOCK ? &opt_clock : id == M_FRONT ? &opt_front : &opt_percent, on = !*opt;
        o = (Object *)DO(app, MUIM_FindUData, id);
        if (o) on = get(o, MUIA_Menuitem_Checked) != 0;
        *opt = on;
        new_title();
    }
    else if (id == M_LOAD || id == M_CPU) opt_cpu = id == M_CPU;
    else if (id > M_SCALE && id <= M_SCALE + 64) opt_scale = (int)(id - M_SCALE);
    else if (id >= M_SCROLL && id < M_SCALE) opt_scroll = (int)(id - M_SCROLL);
    else if (id > M_UPDATE && id < M_SCROLL) { opt_update = (int)(id - M_UPDATE); sum_cpu = 0; n_cpu = 0; }
    MUI_Redraw(graph, MADF_DRAWUPDATE);
    return 0;
}

static void to_front(void)
{
    struct Window *w = (struct Window *)get(win, MUIA_Window_Window);
    if (w && w->WLayer && w->WLayer->front) WindowToFront(w);
}

/* where SysInfo.library can't signal every second: timer.device */
static struct MsgPort *tport;
static struct timerequest *treq;
static int timing;

static void timer_go(void)
{
    treq->tr_node.io_Command = TR_ADDREQUEST;
    treq->tr_time.tv_secs = 1;
    treq->tr_time.tv_micro = 0;
    SendIO((struct IORequest *)treq);
    timing = 1;
}

static int timer_open(void)
{
    if (!(tport = CreateMsgPort())) return 0;
    if (!(treq = (struct timerequest *)CreateIORequest(tport, sizeof(*treq)))) return 0;
    if (OpenDevice((STRPTR)"timer.device", UNIT_VBLANK, (struct IORequest *)treq, 0)) {
        DeleteIORequest((struct IORequest *)treq);
        treq = NULL;
        return 0;
    }
    timer_go();
    return 1;
}

static void timer_close(void)
{
    if (treq) {
        if (timing) { AbortIO((struct IORequest *)treq); WaitIO((struct IORequest *)treq); }
        CloseDevice((struct IORequest *)treq);
        DeleteIORequest((struct IORequest *)treq);
    }
    if (tport) DeleteMsgPort(tport);
}

int main(int argc, char **argv)
{
    struct CustomClass *cc = NULL;
    struct DiskObject *icon = NULL;
    struct SI_Notify *note = NULL;
    Object *strip;
    ULONG sigs = 0, every = 0;
    int i, rc = 20, quit = 0;

    IconBase = OpenLibrary((STRPTR)"icon.library", 37);
    load_settings();
    if (argc == 0) {                            /* Workbench: the icon's tooltypes */
        struct WBStartup *wb = (struct WBStartup *)argv;
        if (wb && wb->sm_NumArgs > 0 && IconBase) {
            BPTR old = CurrentDir(wb->sm_ArgList[0].wa_Lock);
            icon = GetDiskObject(wb->sm_ArgList[0].wa_Name);
            CurrentDir(old);
            if (icon && icon->do_ToolTypes)
                for (i = 0; icon->do_ToolTypes[i]; i++) parse_option((char *)icon->do_ToolTypes[i]);
        }
    } else {
        for (i = 1; i < argc; i++)
            if (!parse_option(argv[i])) {
                printf("ALoadColour: UPDATE=<seconds> SCROLL=<pixels> SCALE=<n> SCALESTEP=<n>\n"
                       "  CURRENT LOAD CLOCK STAYFRONT LABEL=<title> BACKDROP NOSIZEGADGET PERCENT NOPERCENT\n");
                if (IconBase) CloseLibrary(IconBase);
                return 5;
            }
        if (IconBase) icon = GetDiskObject("PROGDIR:ALoadColour");
    }

    if (!(MUIMasterBase = OpenLibrary((STRPTR)"muimaster.library", 11))) {
        say("ALoadColour needs MUI 3 or later\n(muimaster.library).");
        goto out;
    }
    if (!(SysInfoBase = OpenLibrary((STRPTR)"SysInfo.library", 2))) {
        say("ALoadColour shows Executive's figures:\nit needs Executive and its SysInfo.library.");
        goto out;
    }
    if (!(si = InitSysInfo())) {
        say("Executive isn't running.\nStart it, then start ALoadColour again.");
        goto out;
    }
    CyberGfxBase = OpenLibrary((STRPTR)"cybergraphics.library", 40);
    if (!(cc = MUI_CreateCustomClass("Area.mui", 4, aload_entry))) {
        say("MUI couldn't make the graph's class.");
        goto out;
    }
    tick_menus();
    {
        ULONG par[2];
        par[0] = (ULONG)menus; par[1] = 0;
        strip = MUI_MakeObjectA(MUIO_MenustripNM, par);
    }
    if (!build(cc, strip, icon)) {
        say("MUI couldn't make the window.");
        goto out;
    }
    DO(win, MUIM_Notify, MUIA_Window_CloseRequest, TRUE, (ULONG)app, 2, MUIM_Application_ReturnID, ID_QUIT);

    if (si->notify_sig_implemented && (note = AddNotify(si, 0, 0)) != NULL && note->signal >= 0)
        every = 1UL << note->signal;
    else if (timer_open()) every = 1UL << tport->mp_SigBit;

    new_title();
    set(win, MUIA_Window_Open, TRUE);
    if (!get(win, MUIA_Window_Open)) {
        say("The window won't open.");
        quit = 1;
    } else rc = 0;

    while (!quit) {
        ULONG id = DO(app, MUIM_Application_NewInput, (ULONG)&sigs);
        if (id) quit = menu(id);
        if (quit || !sigs) continue;
        sigs = Wait(sigs | every | SIGBREAKF_CTRL_C);
        if (sigs & SIGBREAKF_CTRL_C) quit = 1;
        if (sigs & every) {
            if (treq) {
                if (!CheckIO((struct IORequest *)treq)) continue;
                WaitIO((struct IORequest *)treq);
                timer_go();
            }
            if (measure()) MUI_Redraw(graph, MADF_DRAWUPDATE);
            new_title();
            if (opt_front) to_front();
        }
    }
    set(win, MUIA_Window_Open, FALSE);
out:
    timer_close();
    if (note) RemoveNotify(si, note);
    if (app) MUI_DisposeObject(app);
    if (cc) MUI_DeleteCustomClass(cc);
    if (si) FreeSysInfo(si);
    if (pix) FreeVec(pix);
    if (icon) FreeDiskObject(icon);
    if (CyberGfxBase) CloseLibrary(CyberGfxBase);
    if (SysInfoBase) CloseLibrary(SysInfoBase);
    if (MUIMasterBase) CloseLibrary(MUIMasterBase);
    if (IconBase) CloseLibrary(IconBase);
    return rc;
}
