/*
 * AmiWave - playlist window (GadTools)
 *
 * Add MP3 files (multi-select), add stream addresses, remove, clear,
 * load / save .m3u and .pls, load favourites, double-click to play.
 */
#include <exec/types.h>
#include <exec/memory.h>
#include <dos/dos.h>
#include <intuition/intuition.h>
#include <intuition/gadgetclass.h>
#include <libraries/gadtools.h>
#include <libraries/asl.h>
#include <workbench/startup.h>

#include <proto/exec.h>
#include <proto/dos.h>
#include <proto/intuition.h>
#include <proto/gadtools.h>
#include <proto/asl.h>
#include <proto/graphics.h>

#include <string.h>

#include "app.h"

enum { G_LIST = 1, G_URL, G_ADDURL, G_ADDFILES, G_REMOVE, G_CLEAR, G_PLAY,
       G_LOAD, G_SAVE, G_FAVS, G_UP, G_DOWN, G_RADIO };

static APTR vi;
static struct Gadget *glist, *g_list, *g_url;
static struct FileRequester *fr_files, *fr_lists;
static LONG selected = -1;
static ULONG last_secs, last_micros;
static LONG last_click = -1;

ULONG plwin_sigmask(void)
{
    return app.plwin ? 1UL << app.plwin->UserPort->mp_SigBit : 0;
}

static void detach(void)
{
    if (app.plwin && g_list)
        GT_SetGadgetAttrs(g_list, app.plwin, NULL, GTLV_Labels, ~0UL, TAG_DONE);
}

static void attach(void)
{
    if (app.plwin && g_list) {
        LONG sel = selected >= 0 ? selected : app.cur;
        GT_SetGadgetAttrs(g_list, app.plwin, NULL,
                          GTLV_Labels, AWT &app.pl.list,
                          GTLV_Selected, sel >= 0 ? sel : ~0UL,
                          GTLV_MakeVisible, sel >= 0 ? sel : 0,
                          TAG_DONE);
    }
}

void plwin_update(void)
{
    selected = app.cur;
    detach();
    attach();
}

static WORD pw_w, pw_h;             /* the inner size, kept while AmiWave runs */
static char url_keep[512] = "http://";

/* the gadgets for an inner size of iw x ih; the list takes what is left.
   *min_h: the height they need with a short list (the window's minimum) */
static struct Gadget *make_gadgets(WORD iw, WORD ih, WORD *min_h)
{
    struct NewGadget ng;
    struct Gadget *g;
    struct TextAttr *ta = app.scr->Font;
    WORD fh = ta->ta_YSize, bh = fh + 6, gap = 4, bw, lvh;
    WORD x0 = app.scr->WBorLeft + 6;
    WORD y0 = app.scr->WBorTop + app.scr->Font->ta_YSize + 1 + 6;
    WORD fixed = 6 + gap + 4 * (bh + gap) + 6;     /* all but the list */

    lvh = ih - fixed;
    if (lvh < (fh + 1) * 4 + 4) lvh = (fh + 1) * 4 + 4;
    if (min_h) *min_h = fixed + (fh + 1) * 4 + 4;
    bw = (iw - 12 - 3 * gap) / 4;

    glist = NULL;
    g = CreateContext(&glist);
    memset(&ng, 0, sizeof(ng));
    ng.ng_VisualInfo = vi;
    ng.ng_TextAttr = ta;

    ng.ng_LeftEdge = x0;
    ng.ng_TopEdge = y0;
    ng.ng_Width = iw - 12;
    ng.ng_Height = lvh;
    ng.ng_GadgetText = NULL;
    ng.ng_GadgetID = G_LIST;
    g = g_list = CreateGadget(LISTVIEW_KIND, g, &ng,
                              GTLV_Labels, AWT &app.pl.list,
                              GTLV_ShowSelected, 0,
                              GTLV_Selected, app.cur >= 0 ? app.cur : ~0UL,
                              GTLV_MakeVisible, app.cur >= 0 ? app.cur : 0,
                              TAG_DONE);

    ng.ng_TopEdge = y0 + lvh + gap;
    ng.ng_LeftEdge = x0 + 36;
    ng.ng_Width = iw - 12 - 36 - bw - gap;
    ng.ng_Height = bh;
    ng.ng_GadgetText = (UBYTE *)"URL";
    ng.ng_Flags = PLACETEXT_LEFT;
    ng.ng_GadgetID = G_URL;
    g = g_url = CreateGadget(STRING_KIND, g, &ng, GTST_String, AWT url_keep, GTST_MaxChars, 500, TAG_DONE);

    ng.ng_LeftEdge = x0 + iw - 12 - bw;
    ng.ng_Width = bw;
    ng.ng_GadgetText = (UBYTE *)"Add URL";
    ng.ng_Flags = PLACETEXT_IN;
    ng.ng_GadgetID = G_ADDURL;
    g = CreateGadget(BUTTON_KIND, g, &ng, TAG_DONE);

    /* row 1 */
    ng.ng_TopEdge += bh + gap;
    ng.ng_LeftEdge = x0;
    ng.ng_GadgetText = (UBYTE *)"Add files...";
    ng.ng_GadgetID = G_ADDFILES;
    g = CreateGadget(BUTTON_KIND, g, &ng, TAG_DONE);
    ng.ng_LeftEdge += bw + gap;
    ng.ng_GadgetText = (UBYTE *)"Remove";
    ng.ng_GadgetID = G_REMOVE;
    g = CreateGadget(BUTTON_KIND, g, &ng, TAG_DONE);
    ng.ng_LeftEdge += bw + gap;
    ng.ng_Width = (bw - gap) / 2;
    ng.ng_GadgetText = (UBYTE *)"Up";
    ng.ng_GadgetID = G_UP;
    g = CreateGadget(BUTTON_KIND, g, &ng, TAG_DONE);
    ng.ng_LeftEdge += ng.ng_Width + gap;
    ng.ng_Width = bw - ng.ng_Width - gap;
    ng.ng_GadgetText = (UBYTE *)"Down";
    ng.ng_GadgetID = G_DOWN;
    g = CreateGadget(BUTTON_KIND, g, &ng, TAG_DONE);
    ng.ng_LeftEdge += ng.ng_Width + gap;
    ng.ng_Width = x0 + iw - 12 - ng.ng_LeftEdge;
    ng.ng_GadgetText = (UBYTE *)"Play";
    ng.ng_GadgetID = G_PLAY;
    g = CreateGadget(BUTTON_KIND, g, &ng, TAG_DONE);

    /* row 2 */
    ng.ng_TopEdge += bh + gap;
    ng.ng_LeftEdge = x0;
    ng.ng_Width = bw;
    ng.ng_GadgetText = (UBYTE *)"Load...";
    ng.ng_GadgetID = G_LOAD;
    g = CreateGadget(BUTTON_KIND, g, &ng, TAG_DONE);
    ng.ng_LeftEdge += bw + gap;
    ng.ng_GadgetText = (UBYTE *)"Save...";
    ng.ng_GadgetID = G_SAVE;
    g = CreateGadget(BUTTON_KIND, g, &ng, TAG_DONE);
    ng.ng_LeftEdge += bw + gap;
    ng.ng_GadgetText = (UBYTE *)"Favourites";
    ng.ng_GadgetID = G_FAVS;
    g = CreateGadget(BUTTON_KIND, g, &ng, TAG_DONE);
    ng.ng_LeftEdge += bw + gap;
    ng.ng_Width = x0 + iw - 12 - ng.ng_LeftEdge;
    ng.ng_GadgetText = (UBYTE *)"Clear";
    ng.ng_GadgetID = G_CLEAR;
    g = CreateGadget(BUTTON_KIND, g, &ng, TAG_DONE);

    /* row 3 */
    ng.ng_TopEdge += bh + gap;
    ng.ng_LeftEdge = x0;
    ng.ng_Width = iw - 12;
    ng.ng_GadgetText = (UBYTE *)"Find radio stations...";
    ng.ng_GadgetID = G_RADIO;
    g = CreateGadget(BUTTON_KIND, g, &ng, TAG_DONE);

    if (!g) { FreeGadgets(glist); glist = NULL; }
    return glist;
}

/* the window was resized: new gadgets for the new size */
static void relayout(void)
{
    struct Window *w = app.plwin;
    WORD iw = w->Width - w->BorderLeft - w->BorderRight;
    WORD ih = w->Height - w->BorderTop - w->BorderBottom;
    if (iw == pw_w && ih == pw_h) return;
    if (g_url) aw_strlcpy(url_keep, (char *)((struct StringInfo *)g_url->SpecialInfo)->Buffer, sizeof(url_keep));
    RemoveGList(w, glist, -1);
    FreeGadgets(glist);
    glist = NULL;
    g_list = g_url = NULL;
    pw_w = iw;
    pw_h = ih;
    SetAPen(w->RPort, 0);
    RectFill(w->RPort, w->BorderLeft, w->BorderTop, w->Width - w->BorderRight - 1, w->Height - w->BorderBottom - 1);
    if (make_gadgets(iw, ih, NULL)) {
        AddGList(w, glist, ~0, -1, NULL);
        RefreshGList(glist, w, NULL, -1);
        GT_RefreshWindow(w, NULL);
        attach();
    }
    RefreshWindowFrame(w);
}

BOOL plwin_open(void)
{
    WORD fh, iw, ih, min_h, top_h;

    if (app.plwin) {
        WindowToFront(app.plwin);
        ActivateWindow(app.plwin);
        return TRUE;
    }

    vi = GetVisualInfo(app.scr, TAG_DONE);
    if (!vi) return FALSE;

    fh = app.scr->Font->ta_YSize;
    top_h = app.scr->WBorTop + fh + 1;
    /* the size it had last time, or 440 wide with 12 lines showing */
    iw = pw_w ? pw_w : 440;
    if (pw_h) ih = pw_h;
    else {
        make_gadgets(iw, 0, &min_h);
        if (glist) { FreeGadgets(glist); glist = NULL; }
        ih = min_h + (fh + 1) * 8;
    }
    if (iw > app.scr->Width - 20) iw = app.scr->Width - 20;
    if (ih > app.scr->Height - top_h - 20) ih = app.scr->Height - top_h - 20;
    if (!make_gadgets(iw, ih, &min_h)) {
        FreeVisualInfo(vi);
        vi = NULL;
        return FALSE;
    }
    pw_w = iw;
    pw_h = ih;

    app.plwin = OpenWindowTags(NULL,
        WA_Left, app.win->LeftEdge,
        WA_Top, app.win->TopEdge + app.win->Height + 2 < app.scr->Height - 100 ? app.win->TopEdge + app.win->Height + 2 : 20,
        WA_InnerWidth, iw,
        WA_InnerHeight, ih,
        WA_Title, AWT "AmiWave Playlist",
        WA_PubScreen, AWT app.scr,
        WA_Gadgets, AWT glist,
        WA_DragBar, TRUE,
        WA_DepthGadget, TRUE,
        WA_CloseGadget, TRUE,
        WA_SizeGadget, TRUE,
        WA_SizeBBottom, TRUE,
        WA_MinWidth, 360,
        WA_MinHeight, min_h + top_h + app.scr->WBorBottom + 10,
        WA_MaxWidth, -1,
        WA_MaxHeight, -1,
        WA_Activate, TRUE,
        WA_SimpleRefresh, TRUE,
        WA_AutoAdjust, TRUE,
        WA_IDCMP, LISTVIEWIDCMP | BUTTONIDCMP | STRINGIDCMP | IDCMP_CLOSEWINDOW |
                  IDCMP_REFRESHWINDOW | IDCMP_VANILLAKEY | IDCMP_NEWSIZE,
        TAG_DONE);
    if (!app.plwin) {
        FreeGadgets(glist);
        glist = NULL;
        FreeVisualInfo(vi);
        vi = NULL;
        return FALSE;
    }
    /* the window may have come out smaller than asked (a small screen) */
    if (app.plwin->Width - app.plwin->BorderLeft - app.plwin->BorderRight != iw ||
        app.plwin->Height - app.plwin->BorderTop - app.plwin->BorderBottom != ih) {
        pw_w = pw_h = -1;
        relayout();
    }
    GT_RefreshWindow(app.plwin, NULL);
    selected = app.cur;
    return TRUE;
}

void plwin_close(void)
{
    if (app.plwin) {
        if (g_url) aw_strlcpy(url_keep, (char *)((struct StringInfo *)g_url->SpecialInfo)->Buffer, sizeof(url_keep));
        CloseWindow(app.plwin);
        app.plwin = NULL;
    }
    if (glist) { FreeGadgets(glist); glist = NULL; }
    if (vi) { FreeVisualInfo(vi); vi = NULL; }
    g_list = g_url = NULL;
}

void plwin_cleanup(void)
{
    if (fr_files) { FreeAslRequest(fr_files); fr_files = NULL; }
    if (fr_lists) { FreeAslRequest(fr_lists); fr_lists = NULL; }
}

/* ---- actions ---- */

void plwin_add_files(void)
{
    LONG i, first = app.pl.count;
    char path[600];
    if (!fr_files)
        fr_files = AllocAslRequestTags(ASL_FileRequest,
                                       ASLFR_TitleText, AWT "Add MP3 files",
                                       ASLFR_DoMultiSelect, TRUE,
                                       ASLFR_DoPatterns, TRUE,
                                       ASLFR_InitialPattern, AWT "#?.(mp3|mp2|mpa|flac|ogg|oga|m3u|pls)",
                                       ASLFR_RejectIcons, TRUE,
                                       TAG_DONE);
    if (!fr_files) return;
    if (app.plwin) {
        if (!AslRequestTags(fr_files, ASLFR_Window, AWT app.plwin, ASLFR_SleepWindow, TRUE, TAG_DONE))
            return;
    } else {
        /* from the main window (a skin): a size and place of our own, as
           ASL makes a useless one from a window without a title bar */
        struct Screen *sc = app.scr;
        WORD rw = 360, rh = sc->Height * 6 / 10, rl, rt;
        if (rh < 200) rh = 200;
        if (rh > sc->Height - 20) rh = sc->Height - 20;
        rl = app.win ? app.win->LeftEdge + 20 : 40;
        rt = app.win ? app.win->TopEdge + 10 : 20;
        if (rl + rw > sc->Width) rl = sc->Width - rw;
        if (rt + rh > sc->Height) rt = sc->Height - rh;
        if (rl < 0) rl = 0;
        if (rt < sc->BarHeight + 1) rt = sc->BarHeight + 1;
        if (!AslRequestTags(fr_files, ASLFR_Window, AWT app.win, ASLFR_SleepWindow, TRUE,
                            ASLFR_InitialLeftEdge, rl, ASLFR_InitialTopEdge, rt,
                            ASLFR_InitialWidth, rw, ASLFR_InitialHeight, rh, TAG_DONE))
            return;
    }

    detach();
    if (fr_files->fr_NumArgs > 0) {
        for (i = 0; i < fr_files->fr_NumArgs; i++) {
            struct WBArg *a = &fr_files->fr_ArgList[i];
            if (!NameFromLock(a->wa_Lock, (STRPTR)path, sizeof(path))) continue;
            AddPart((STRPTR)path, a->wa_Name, sizeof(path));
            {
                LONG l = strlen(path);
                if (l > 4 && (!strcmp(path + l - 4, ".m3u") || !strcmp(path + l - 4, ".pls")))
                    pl_load(&app.pl, path);
                else
                    pl_add(&app.pl, path, NULL);
            }
        }
    } else if (fr_files->fr_File && fr_files->fr_File[0]) {
        aw_strlcpy(path, (char *)fr_files->fr_Drawer, sizeof(path));
        AddPart((STRPTR)path, fr_files->fr_File, sizeof(path));
        pl_add(&app.pl, path, NULL);
    }
    attach();
    app_playlist_changed();
    if (app.cur < 0 && app.pl.count > first) selected = first;
}

static BOOL ask_list_file(char *out, LONG size, BOOL save)
{
    if (!fr_lists)
        fr_lists = AllocAslRequestTags(ASL_FileRequest,
                                       ASLFR_DoPatterns, TRUE,
                                       ASLFR_InitialPattern, AWT "#?.(m3u|pls)",
                                       ASLFR_RejectIcons, TRUE,
                                       TAG_DONE);
    if (!fr_lists) return FALSE;
    if (!AslRequestTags(fr_lists,
                        ASLFR_Window, AWT app.plwin,
                        ASLFR_SleepWindow, TRUE,
                        ASLFR_TitleText, AWT(save ? "Save playlist" : "Load playlist"),
                        ASLFR_DoSaveMode, save,
                        TAG_DONE))
        return FALSE;
    if (!fr_lists->fr_File || !fr_lists->fr_File[0]) return FALSE;
    aw_strlcpy(out, (char *)fr_lists->fr_Drawer, size);
    AddPart((STRPTR)out, fr_lists->fr_File, size);
    if (save) {
        LONG l = strlen(out);
        if (l < 4 || (strcmp(out + l - 4, ".m3u") && strcmp(out + l - 4, ".pls")))
            strncat(out, ".m3u", size - l - 1);
    }
    return TRUE;
}

static void add_url(void)
{
    char *s = (char *)((struct StringInfo *)g_url->SpecialInfo)->Buffer;
    char buf[512];
    while (*s == ' ') s++;
    if (strlen(s) < 10 || strncmp(s, "http", 4) != 0) {
        DisplayBeep(app.scr);
        return;
    }
    aw_strlcpy(buf, s, sizeof(buf));
    detach();
    pl_add(&app.pl, buf, NULL);
    selected = app.pl.count - 1;
    attach();
    GT_SetGadgetAttrs(g_url, app.plwin, NULL, GTST_String, AWT "http://", TAG_DONE);
    app_playlist_changed();
}

static void remove_selected(void)
{
    struct PlItem *it = pl_get(&app.pl, selected);
    if (!it) return;
    detach();
    if (selected == app.cur) {
        app_stop();
        app.cur = -1;
    } else if (selected < app.cur)
        app.cur--;
    pl_remove(&app.pl, it);
    if (selected >= app.pl.count) selected = app.pl.count - 1;
    attach();
    app_playlist_changed();
}

/* the main window's skinned playlist removes an entry */
void plwin_remove(LONG index)
{
    selected = index;
    remove_selected();
}

static void move_selected(int dir)
{
    struct PlItem *it = pl_get(&app.pl, selected);
    struct Node *n;
    LONG to = selected + dir;
    if (!it || to < 0 || to >= app.pl.count) return;
    detach();
    n = &it->node;
    if (dir < 0) {
        struct Node *before = n->ln_Pred->ln_Pred;
        Remove(n);
        /* before is the list header when moving to the top */
        Insert(&app.pl.list, n, before == (struct Node *)&app.pl.list ? NULL : before);
    } else {
        struct Node *after = n->ln_Succ;
        Remove(n);
        Insert(&app.pl.list, n, after);
    }
    if (app.cur == selected) app.cur = to;
    else if (app.cur == to) app.cur = selected;
    selected = to;
    attach();
}

void plwin_handle(void)
{
    struct IntuiMessage *im;
    char path[600];
    BOOL close = FALSE;

    if (!app.plwin) return;
    while (app.plwin && (im = GT_GetIMsg(app.plwin->UserPort)) != NULL) {
        ULONG cls = im->Class;
        UWORD code = im->Code;
        ULONG secs = im->Seconds, micros = im->Micros;
        struct Gadget *gad = (struct Gadget *)im->IAddress;
        GT_ReplyIMsg(im);

        switch (cls) {
        case IDCMP_CLOSEWINDOW:
            close = TRUE;
            break;
        case IDCMP_GADGETDOWN:
        case IDCMP_MOUSEMOVE:
            /* a list being scrolled: the main window waits a moment, so
               these come in as they happen and not in jumps */
            app.ui_hold = 8;
            break;
        case IDCMP_REFRESHWINDOW:
            GT_BeginRefresh(app.plwin);
            GT_EndRefresh(app.plwin, TRUE);
            break;
        case IDCMP_NEWSIZE:
            relayout();
            break;
        case IDCMP_VANILLAKEY:
            if (code == 27) close = TRUE;
            break;
        case IDCMP_GADGETUP:
            switch (gad->GadgetID) {
            case G_LIST:
                if ((LONG)code == last_click && DoubleClick(last_secs, last_micros, secs, micros)) {
                    app_play(code);
                    last_click = -1;
                } else {
                    last_click = code;
                    last_secs = secs;
                    last_micros = micros;
                }
                selected = code;
                break;
            case G_URL:
                if (code == 0 || code == 13 || code == 10) add_url();   /* Return */
                break;
            case G_ADDURL:   add_url(); break;
            case G_ADDFILES: plwin_add_files(); break;
            case G_RADIO:    radiowin_open(); break;
            case G_REMOVE:   remove_selected(); break;
            case G_UP:       move_selected(-1); break;
            case G_DOWN:     move_selected(1); break;
            case G_PLAY:
                if (selected >= 0) app_play(selected);
                else if (app.pl.count) app_play(0);
                break;
            case G_CLEAR:
                app_stop();
                detach();
                pl_clear(&app.pl);
                app.cur = -1;
                selected = -1;
                attach();
                app_playlist_changed();
                break;
            case G_FAVS:
                {
                    struct Node *n;
                    detach();
                    for (n = app.favs.list.lh_Head; n->ln_Succ; n = n->ln_Succ) {
                        struct PlItem *f = (struct PlItem *)n;
                        if (!pl_find(&app.pl, f->location)) pl_add(&app.pl, f->location, f->name);
                    }
                    attach();
                    app_playlist_changed();
                }
                break;
            case G_LOAD:
                if (ask_list_file(path, sizeof(path), FALSE)) {
                    detach();
                    pl_load(&app.pl, path);
                    attach();
                    app_playlist_changed();
                }
                break;
            case G_SAVE:
                if (ask_list_file(path, sizeof(path), TRUE))
                    if (!pl_save(&app.pl, path)) DisplayBeep(app.scr);
                break;
            }
            break;
        }
    }
    if (close) plwin_close();
}
