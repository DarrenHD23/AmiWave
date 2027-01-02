/*
 * AmiWave - the environment variables window (GadTools)
 *
 * Every ENV: variable AmiWave reads (and a few of the DSP3210 and MHI
 * drivers it works with), each with its value and a line saying what it
 * does. Use sets them in ENV: (until the Amiga is restarted), Save in
 * ENV: and ENVARC: (for good). An empty value, or "(not set)", removes
 * the variable.
 */
#include "platform.h"
#include <exec/types.h>
#include <exec/memory.h>
#include <intuition/intuition.h>
#include <intuition/gadgetclass.h>
#include <libraries/gadtools.h>
#include <dos/var.h>

#include <proto/exec.h>
#include <proto/intuition.h>
#include <proto/gadtools.h>
#include <proto/graphics.h>
#include <proto/dos.h>

#include <string.h>
#include <stdio.h>

#include "app.h"

#ifdef __amigaos4__
#define DeleteFile(n) Delete(n)     /* OS4's name for it */
#endif

struct EnvVar {
    const char *name;
    const char *const *choices;     /* a cycle gadget; NULL: a text box. Choice 0 = not set */
    const char *help;
    const char *const *flags;       /* instead: words that are on or off (check boxes) */
};

static const char *const ch_dspimdct[] = { "(default)", "on", "off", NULL };
static const char *const ch_dspram[]   = { "(follow DSPCOMPAT)", "chip", "board", "card", NULL };
static const char *const ch_onoff[]    = { "(not set: off)", "on", NULL };
static const char *const ch_compat[]   = { "(not set)", "1", NULL };
static const char *const ch_mhibuf[]   = { "(default)", "8", "16", "24", "32", "48", "64", NULL };
static const char *const fl_dspmpeg[]  = { "L2MONO", "QUAL", "HQUAL", NULL };

static const struct EnvVar vars[] = {
#ifndef AW_NO_DSP
    { "AmiWave/DSPIMDCT", ch_dspimdct,
      "68k + DSP3210: the DSP does the IMDCT too. Default: on at half quality, off at full (next track)" },
    { "AmiWave/DSPRAM", ch_dspram,
      "68k + DSP3210: DSP buffers in Chip RAM (compatible), the motherboard's RAM (board) or the accelerator's (card). DSPCOMPAT set: chip (next track)" },
    { "DSPCOMPAT", ch_compat,
      "dsp3210.library: compatibility mode, DSP code and data in Chip RAM (some accelerators need it)" },
    { "DSP3210MPEG", NULL,
      "Wrangler's dsp3210mpeg.device: MP2 in mono; QUAL half, HQUAL full sample rate", fl_dspmpeg },
#endif
#ifdef __mc68000__
    { "AmiWave/MHIBuf", ch_mhibuf,
      "MHI decoders: buffer size in KB (default: 16, or 32 with mhiz3660)" },
    { "MHIMDEV", NULL,
      "mhimdev.library: the MPEG device and unit it uses, e.g. dsp3210mpeg.device 0" },
#endif
    { "AmiWave/Debug", ch_onoff,
      "AmiWave says what it is doing in the Shell it was started from (next start)" },
};
#define NVARS ((int)(sizeof(vars) / sizeof(vars[0])))

enum { G_VAR0 = 100, G_FLAG0 = 200, G_SAVE = 1, G_USE, G_CANCEL };
#define MAXFLAGS 4

static struct Window *win;
static APTR vi;
static struct Gadget *glist, *g_var[NVARS], *g_status;
static UBYTE flagset[NVARS];        /* the check boxes that are on, a bit each */
static char val[NVARS][128];        /* the values shown (text boxes) */
static int sel[NVARS];              /* the choices shown (cycles) */
static char status[100];
static WORD win_w, win_h, win_x = -1, win_y;

ULONG envwin_sigmask(void)
{
    return win ? 1UL << win->UserPort->mp_SigBit : 0;
}

/* the value in ENV: now, into val[] / sel[] */
static void load_values(void)
{
    int i, k;
    for (i = 0; i < NVARS; i++) {
        char v[128];
        LONG n = GetVar((STRPTR)vars[i].name, (STRPTR)v, sizeof(v), GVF_GLOBAL_ONLY);
        if (n < 0) v[0] = 0;
        aw_strlcpy(val[i], v, sizeof(val[i]));
        sel[i] = 0;
        flagset[i] = 0;
        if (vars[i].flags) {
            const char *p = v;
            while (*p) {
                char w[16];
                int n2 = 0;
                while (*p == ' ' || *p == ',') p++;
                while (*p && *p != ' ' && *p != ',' && n2 < 15) w[n2++] = *p++;
                w[n2] = 0;
                while (*p && *p != ' ' && *p != ',') p++;
                for (k = 0; n2 && vars[i].flags[k]; k++) {
                    const char *a = vars[i].flags[k], *b = w;
                    while (*a && (*a | 32) == (*b | 32)) a++, b++;
                    if (!*a && !*b) flagset[i] |= 1 << k;
                }
            }
        }
        if (vars[i].choices) {
            if (n >= 0) sel[i] = 1;             /* set, to something not in the list: the first value */
            for (k = 1; vars[i].choices[k]; k++) {
                const char *a = vars[i].choices[k], *b = v;
                while (*a && (*a | 32) == (*b | 32)) a++, b++;
                if (!*a && !*b) { sel[i] = k; break; }
            }
        }
    }
}

/* the text boxes' contents into val[] */
static void keep_text(void)
{
    int i;
    for (i = 0; i < NVARS; i++)
        if (!vars[i].choices && !vars[i].flags && g_var[i])
            aw_strlcpy(val[i], (char *)((struct StringInfo *)g_var[i]->SpecialInfo)->Buffer, sizeof(val[i]));
}

static void set_status(const char *s)
{
    aw_strlcpy(status, s, sizeof(status));
    if (win && g_status) GT_SetGadgetAttrs(g_status, win, NULL, GTTX_Text, AWT status, TAG_DONE);
}

/* one value, from val[] / sel[]: "" when not set */
static const char *value_of(int i)
{
    static char words[64];
    int k;
    if (vars[i].choices) return sel[i] ? vars[i].choices[sel[i]] : "";
    if (vars[i].flags) {
        words[0] = 0;
        for (k = 0; vars[i].flags[k]; k++)
            if (flagset[i] & (1 << k)) {
                if (words[0]) strncat(words, " ", sizeof(words) - strlen(words) - 1);
                strncat(words, vars[i].flags[k], sizeof(words) - strlen(words) - 1);
            }
        return words;
    }
    return val[i];
}

/* ENVARC:name: written, or deleted when value is empty */
static BOOL save_arc(const char *name, const char *value)
{
    char path[80];
    BPTR fh;
    aw_strlcpy(path, "ENVARC:", sizeof(path));
    strncat(path, name, sizeof(path) - strlen(path) - 1);
    if (!value[0]) { DeleteFile((STRPTR)path); return TRUE; }
    fh = Open((STRPTR)path, MODE_NEWFILE);
    if (!fh && strchr(name, '/')) {            /* ENVARC:AmiWave isn't there yet */
        char dir[80];
        BPTR l;
        aw_strlcpy(dir, path, sizeof(dir));
        *strrchr(dir, '/') = 0;
        l = CreateDir((STRPTR)dir);
        if (l) UnLock(l);
        fh = Open((STRPTR)path, MODE_NEWFILE);
    }
    if (!fh) return FALSE;
    Write(fh, (APTR)value, strlen(value));
    Close(fh);
    return TRUE;
}

static BOOL apply(BOOL save)
{
    int i, bad = 0;
    BOOL mhi = FALSE;
    keep_text();
    for (i = 0; i < NVARS; i++) {
        const char *v = value_of(i);
        if (!strcmp(vars[i].name, "DSP3210MPEG") || !strcmp(vars[i].name, "MHIMDEV")) {
            char was[128];
            if (GetVar((STRPTR)vars[i].name, (STRPTR)was, sizeof(was), GVF_GLOBAL_ONLY) < 0) was[0] = 0;
            if (strcmp(was, v)) mhi = TRUE;
        }
        if (v[0]) {
            if (!SetVar((STRPTR)vars[i].name, (STRPTR)v, strlen(v), GVF_GLOBAL_ONLY)) bad++;
        } else
            DeleteVar((STRPTR)vars[i].name, GVF_GLOBAL_ONLY);
        if (save && !save_arc(vars[i].name, v)) bad++;
    }
    if (bad) set_status(save ? "Some could not be saved (is ENVARC: writable?)" : "Some could not be set");
    if (mhi) app_mhi_env_changed();
    return bad == 0;
}

#define HELP_LINES 6
static char help_buf[NVARS][200];           /* the help, a 0 where a line ends */
static const char *help_at[NVARS][HELP_LINES];
static WORD help_n[NVARS], low_h;

/* vars[i].help in lines of at most width pixels, broken between words */
static void wrap_help(struct RastPort *rp, int i, WORD width, int lim)
{
    char *p = help_buf[i];
    int n = 0;
    aw_strlcpy(p, vars[i].help, sizeof(help_buf[i]));
    for (;;) {
        char *q = p, *cut = NULL;
        help_at[i][n++] = p;
        if (n >= lim) break;                /* the rest in the last one */
        for (;;) {
            while (*q && *q != ' ') q++;
            if (cut && TextLength(rp, (STRPTR)p, q - p) > width) break;
            cut = q;                        /* one word at least */
            if (!*q) break;
            q++;
        }
        if (!*cut) break;
        *cut = 0;
        p = cut + 1;
    }
    help_n[i] = n;
}

/* the gadgets for an inner size of iw x ih */
static WORD needed_height(WORD bh, WORD fh, WORD gap, int lim)
{
    WORD h = 6 + 2 * bh + gap + 6;
    int i;
    for (i = 0; i < NVARS; i++) {
        int n = help_n[i] < lim ? help_n[i] : lim;
        h += bh + 1 + n * (fh + 1) - 1 + 2 * gap;
    }
    return h;
}

/* min_h: the height everything needs at this width, its help in several lines
   where it has to be. Given less (ih), fewer lines are used, down to one
   (low_h), the last one cut off at the edge */
static struct Gadget *make_gadgets(WORD iw, WORD ih, WORD *min_w, WORD *min_h)
{
    struct NewGadget ng;
    struct Gadget *g;
    struct TextAttr *ta = app.scr->Font;
    struct RastPort rp;
    WORD fh = ta->ta_YSize, bh = fh + 6, gap = 3, lw = 0, bw, i;
    WORD x0 = app.scr->WBorLeft + 6;
    WORD y0 = app.scr->WBorTop + app.scr->Font->ta_YSize + 1 + 6;
    struct TextFont *tf = OpenFont(ta);

    WORD cw[NVARS], nw[NVARS], k, widest = 0, avail;
    int lim = HELP_LINES;
    InitRastPort(&rp);
    if (tf) SetFont(&rp, tf);
    for (i = 0; i < NVARS; i++) {
        WORD w = TextLength(&rp, (STRPTR)vars[i].name, strlen(vars[i].name));
        nw[i] = w;
        if (w > lw) lw = w;
        cw[i] = 0;
        if (vars[i].choices) {          /* a cycle just wide enough for its longest choice */
            for (k = 0; vars[i].choices[k]; k++) {
                WORD t = TextLength(&rp, (STRPTR)vars[i].choices[k], strlen(vars[i].choices[k]));
                if (t > cw[i]) cw[i] = t;
            }
            cw[i] += 40;
        } else if (vars[i].flags) {     /* check boxes with their words */
            for (k = 0; vars[i].flags[k]; k++)
                cw[i] += 26 + 8 + TextLength(&rp, (STRPTR)vars[i].flags[k], strlen(vars[i].flags[k])) + 12;
        }
        if (cw[i] > widest) widest = cw[i];
    }
    lw += 12;
    *min_w = lw + (widest > 200 ? widest : 200) + 12;
    for (i = 0; i < NVARS; i++) wrap_help(&rp, i, iw - 12 - 8 - 4, HELP_LINES);
    avail = app.scr->Height - (app.scr->WBorTop + fh + 1) - app.scr->WBorBottom - 20;
    while (lim > 1 && needed_height(bh, fh, gap, lim) > avail) lim--;
    *min_h = needed_height(bh, fh, gap, lim);
    if (ih > 0)
        while (lim > 1 && needed_height(bh, fh, gap, lim) > ih) lim--;
    low_h = needed_height(bh, fh, gap, 1);
    for (i = 0; i < NVARS; i++) wrap_help(&rp, i, iw - 12 - 8 - 4, lim);
    if (tf) CloseFont(tf);
    if (ih < needed_height(bh, fh, gap, lim)) ih = needed_height(bh, fh, gap, lim);

    glist = NULL;
    memset(g_var, 0, sizeof(g_var));
    g = CreateContext(&glist);
    memset(&ng, 0, sizeof(ng));
    ng.ng_VisualInfo = vi;
    ng.ng_TextAttr = ta;
    ng.ng_TopEdge = y0;
    for (i = 0; i < NVARS; i++) {
        ng.ng_LeftEdge = x0 + lw;
        ng.ng_Width = iw - 12 - lw;
        ng.ng_Height = bh;
        ng.ng_GadgetText = (UBYTE *)vars[i].name;
        ng.ng_Flags = PLACETEXT_LEFT;
        ng.ng_GadgetID = G_VAR0 + i;
        if (vars[i].choices) {
            if (cw[i] < ng.ng_Width) ng.ng_Width = cw[i];
            g = g_var[i] = CreateGadget(CYCLE_KIND, g, &ng, GTCY_Labels, AWT vars[i].choices, GTCY_Active, sel[i], TAG_DONE);
        } else if (vars[i].flags) {
            WORD x = ng.ng_LeftEdge, top = ng.ng_TopEdge;
            /* the name: check boxes have their own words beside them */
            ng.ng_LeftEdge = x - 8 - nw[i];
            ng.ng_TopEdge = top + (bh - fh) / 2;
            ng.ng_Width = nw[i] + 2;
            ng.ng_Height = fh + 1;
            ng.ng_GadgetText = NULL;
            ng.ng_GadgetID = 0;
            g = CreateGadget(TEXT_KIND, g, &ng, GTTX_Text, AWT vars[i].name, TAG_DONE);
            for (k = 0; vars[i].flags[k] && k < MAXFLAGS; k++) {
                struct RastPort r2;
                WORD tw;
                InitRastPort(&r2);
                tf = OpenFont(ta);
                if (tf) SetFont(&r2, tf);
                tw = TextLength(&r2, (STRPTR)vars[i].flags[k], strlen(vars[i].flags[k]));
                if (tf) CloseFont(tf);
                ng.ng_LeftEdge = x;
                ng.ng_TopEdge = top + (bh - 11) / 2;
                ng.ng_Width = 26;
                ng.ng_Height = 11;
                ng.ng_GadgetText = (UBYTE *)vars[i].flags[k];
                ng.ng_Flags = PLACETEXT_RIGHT;
                ng.ng_GadgetID = G_FLAG0 + i * MAXFLAGS + k;
                g = CreateGadget(CHECKBOX_KIND, g, &ng, GTCB_Checked, (flagset[i] >> k) & 1, GTCB_Scaled, TRUE, TAG_DONE);
                x += 26 + 8 + tw + 12;
            }
            ng.ng_TopEdge = top;
            g_var[i] = g;
        } else
            g = g_var[i] = CreateGadget(STRING_KIND, g, &ng, GTST_MaxChars, 120, GTST_String, AWT val[i], TAG_DONE);
        /* what it does, under it */
        ng.ng_TopEdge += bh + 1;
        ng.ng_LeftEdge = x0 + 8;
        ng.ng_Width = iw - 12 - 8;
        ng.ng_Height = fh + 1;
        ng.ng_GadgetText = NULL;
        ng.ng_GadgetID = 0;
        for (k = 0; k < help_n[i]; k++) {
            g = CreateGadget(TEXT_KIND, g, &ng, GTTX_Text, AWT help_at[i][k], GTTX_Clipped, TRUE, TAG_DONE);
            ng.ng_TopEdge += fh + 1;
        }
        ng.ng_TopEdge += 2 * gap - 1;
    }

    /* buttons, at the bottom */
    bw = (iw - 12 - 2 * 4) / 3;
    ng.ng_TopEdge = y0 - 6 + ih - 6 - 2 * bh - gap;
    ng.ng_LeftEdge = x0;
    ng.ng_Width = bw;
    ng.ng_Height = bh;
    ng.ng_Flags = PLACETEXT_IN;
    ng.ng_GadgetText = (UBYTE *)"Save";
    ng.ng_GadgetID = G_SAVE;
    g = CreateGadget(BUTTON_KIND, g, &ng, TAG_DONE);
    ng.ng_LeftEdge += bw + 4;
    ng.ng_GadgetText = (UBYTE *)"Use";
    ng.ng_GadgetID = G_USE;
    g = CreateGadget(BUTTON_KIND, g, &ng, TAG_DONE);
    ng.ng_LeftEdge += bw + 4;
    ng.ng_Width = x0 + iw - 12 - ng.ng_LeftEdge;
    ng.ng_GadgetText = (UBYTE *)"Cancel";
    ng.ng_GadgetID = G_CANCEL;
    g = CreateGadget(BUTTON_KIND, g, &ng, TAG_DONE);

    ng.ng_LeftEdge = x0;
    ng.ng_TopEdge += bh + gap;
    ng.ng_Width = iw - 12;
    ng.ng_GadgetText = NULL;
    ng.ng_GadgetID = 0;
    g = g_status = CreateGadget(TEXT_KIND, g, &ng, GTTX_Text, AWT status, GTTX_Border, TRUE, GTTX_Clipped, TRUE, TAG_DONE);

    if (!g) { FreeGadgets(glist); glist = NULL; }
    return glist;
}

static void relayout(void)
{
    WORD iw = win->Width - win->BorderLeft - win->BorderRight;
    WORD ih = win->Height - win->BorderTop - win->BorderBottom;
    WORD mw, mh;
    if (iw == win_w && ih == win_h) return;
    keep_text();
    RemoveGList(win, glist, -1);
    FreeGadgets(glist);
    glist = NULL;
    g_status = NULL;
    win_w = iw;
    win_h = ih;
    SetAPen(win->RPort, 0);
    RectFill(win->RPort, win->BorderLeft, win->BorderTop, win->Width - win->BorderRight - 1, win->Height - win->BorderBottom - 1);
    if (make_gadgets(iw, ih, &mw, &mh)) {
        AddGList(win, glist, ~0, -1, NULL);
        RefreshGList(glist, win, NULL, -1);
        GT_RefreshWindow(win, NULL);
    }
    RefreshWindowFrame(win);
    if (glist && mh > ih) {             /* narrower, so more lines: taller (IDCMP_NEWSIZE follows) */
        WORD h = win->Height + mh - ih, y = win->TopEdge;
        if (h > app.scr->Height) h = app.scr->Height;
        if (y + h > app.scr->Height) y = app.scr->Height - h;
        if (h > win->Height) ChangeWindowBox(win, win->LeftEdge, y, win->Width, h);
    }
}

void envwin_close(void)
{
    if (win) {
        win_x = win->LeftEdge;
        win_y = win->TopEdge;
        CloseWindow(win);
        win = NULL;
    }
    if (glist) { FreeGadgets(glist); glist = NULL; }
    if (vi) { FreeVisualInfo(vi); vi = NULL; }
    memset(g_var, 0, sizeof(g_var));
    g_status = NULL;
}

BOOL envwin_open(void)
{
    WORD iw, ih, mw, mh, fh, top_h, i;
    if (win) { WindowToFront(win); ActivateWindow(win); return TRUE; }
    load_values();
    status[0] = 0;
    vi = GetVisualInfo(app.scr, TAG_DONE);
    if (!vi) return FALSE;
    fh = app.scr->Font->ta_YSize;
    top_h = app.scr->WBorTop + fh + 1;
    make_gadgets(400, 0, &mw, &mh);
    if (glist) { FreeGadgets(glist); glist = NULL; }
    iw = win_w > 0 ? win_w : mw + 200;
    if (iw > app.scr->Width - 20) iw = app.scr->Width - 20;
    make_gadgets(iw, 0, &i, &mh);       /* how tall, at that width */
    if (glist) { FreeGadgets(glist); glist = NULL; }
    ih = win_h > mh ? win_h : mh;
    if (ih > app.scr->Height - top_h - 20) ih = app.scr->Height - top_h - 20;
    if (!make_gadgets(iw, ih, &mw, &mh)) { FreeVisualInfo(vi); vi = NULL; return FALSE; }
    win_w = iw;
    win_h = ih;
    if (win_x < 0) { win_x = app.win->LeftEdge + 20; win_y = app.win->TopEdge + 20; }
    win = OpenWindowTags(NULL,
        WA_Left, win_x,
        WA_Top, win_y,
        WA_InnerWidth, iw,
        WA_InnerHeight, ih,
        WA_Title, AWT "AmiWave Environment Variables",
        WA_PubScreen, AWT app.scr,
        WA_Gadgets, AWT glist,
        WA_DragBar, TRUE,
        WA_DepthGadget, TRUE,
        WA_CloseGadget, TRUE,
        WA_SizeGadget, TRUE,
        WA_SizeBBottom, TRUE,
        WA_MinWidth, mw + app.scr->WBorLeft + app.scr->WBorRight + 18,
        WA_MinHeight, low_h + top_h + app.scr->WBorBottom + 10,
        WA_MaxWidth, -1,
        WA_MaxHeight, -1,
        WA_Activate, TRUE,
        WA_SimpleRefresh, TRUE,
        WA_AutoAdjust, TRUE,
        WA_IDCMP, BUTTONIDCMP | STRINGIDCMP | CYCLEIDCMP | CHECKBOXIDCMP | TEXTIDCMP | IDCMP_CLOSEWINDOW |
                  IDCMP_REFRESHWINDOW | IDCMP_VANILLAKEY | IDCMP_NEWSIZE,
        TAG_DONE);
    if (!win) { FreeGadgets(glist); glist = NULL; FreeVisualInfo(vi); vi = NULL; return FALSE; }
    if (win->Width - win->BorderLeft - win->BorderRight != iw ||
        win->Height - win->BorderTop - win->BorderBottom != ih) {
        win_w = win_h = -1;
        relayout();
    }
    GT_RefreshWindow(win, NULL);
    return TRUE;
}

void envwin_handle(void)
{
    struct IntuiMessage *im;
    BOOL close = FALSE;
    if (!win) return;
    while (win && (im = GT_GetIMsg(win->UserPort)) != NULL) {
        ULONG cls = im->Class;
        UWORD code = im->Code;
        struct Gadget *gad = (struct Gadget *)im->IAddress;
        GT_ReplyIMsg(im);
        switch (cls) {
        case IDCMP_CLOSEWINDOW: close = TRUE; break;
        case IDCMP_REFRESHWINDOW:
            GT_BeginRefresh(win);
            GT_EndRefresh(win, TRUE);
            break;
        case IDCMP_NEWSIZE: relayout(); break;
        case IDCMP_VANILLAKEY:
            if (code == 27) close = TRUE;
            break;
        case IDCMP_GADGETUP:
            if (gad->GadgetID >= G_VAR0 && gad->GadgetID < G_VAR0 + NVARS) {
                int i = gad->GadgetID - G_VAR0;
                if (vars[i].choices) sel[i] = code;
            } else if (gad->GadgetID >= G_FLAG0 && gad->GadgetID < G_FLAG0 + NVARS * MAXFLAGS) {
                int i = (gad->GadgetID - G_FLAG0) / MAXFLAGS, k = (gad->GadgetID - G_FLAG0) % MAXFLAGS;
                if (gad->Flags & GFLG_SELECTED) flagset[i] |= 1 << k; else flagset[i] &= ~(1 << k);
            } else if (gad->GadgetID == G_SAVE) close = apply(TRUE);
            else if (gad->GadgetID == G_USE) close = apply(FALSE);
            else if (gad->GadgetID == G_CANCEL) close = TRUE;
            break;
        }
    }
    if (close) envwin_close();
}
