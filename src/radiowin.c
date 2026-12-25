/*
 * AmiWave - radio station window (GadTools)
 *
 * Like Battery Buddy's station list: the most popular stations, a search
 * box and a few genres, from the free radio-browser.info directory, plus
 * your favourites. Double-click (or Play) to listen, Add puts it in the
 * playlist, Favourite (or F) adds or removes the star.
 */
#include "platform.h"
#include <exec/types.h>
#include <exec/memory.h>
#include <intuition/intuition.h>
#include <intuition/gadgetclass.h>
#include <libraries/gadtools.h>

#include <proto/exec.h>
#include <proto/intuition.h>
#include <proto/gadtools.h>
#include <clib/alib_protos.h>

#include <string.h>
#include <stdio.h>

#include "app.h"
#include "radio.h"

enum { G_TEXT = 1, G_GO, G_GENRE, G_LIST, G_PLAY, G_ADD, G_FAV, G_STATUS };

static const char *const genre_label[] = {
    "Top stations", "Your favourites", "Pop", "Rock", "Jazz", "Classical", "Country",
    "Electronic", "Hip hop", "Oldies", "80s", "Chillout", "Ambient", "Dance",
    "News", "Talk", NULL
};
static const char *const genre_tag[] = {
    NULL, NULL, "pop", "rock", "jazz", "classical", "country",
    "electronic", "hiphop", "oldies", "80s", "chillout", "ambient", "dance",
    "news", "talk"
};
#define G_FAVOURITES 1

static APTR vi;
static struct Gadget *glist, *g_text, *g_list, *g_status, *g_genre;
static struct RadioResult *shown, *incoming;
static struct List list;
static struct Node *nodes;
static char (*labels)[128];
static LONG selected = -1, last_click = -1;
static ULONG last_secs, last_micros;
static BYTE sig = -1;
static int genre;
static char status[80];

ULONG radiowin_sigmask(void)
{
    ULONG m = sig >= 0 ? 1UL << sig : 0;
    if (app.radiowin) m |= 1UL << app.radiowin->UserPort->mp_SigBit;
    return m;
}

static void set_status(const char *s)
{
    aw_strlcpy(status, s, sizeof(status));
    if (app.radiowin && g_status)
        GT_SetGadgetAttrs(g_status, app.radiowin, NULL, GTTX_Text, AWT status, TAG_DONE);
}

static BOOL is_fav(const char *url)
{
    return pl_find(&app.favs, url) != NULL;
}

/* rebuilds the list's lines from `shown` */
static void fill_list(void)
{
    int i;
    if (!shown || !nodes) return;
    if (app.radiowin && g_list) GT_SetGadgetAttrs(g_list, app.radiowin, NULL, GTLV_Labels, ~0UL, TAG_DONE);
    NewList(&list);
    for (i = 0; i < shown->n; i++) {
        struct Station *s = &shown->st[i];
        char *l = labels[i];
        aw_strlcpy(l, is_fav(s->url) ? "* " : "  ", 128);
        /* https:// stations take longer to start (AmiSSL): say so up front */
        if (!strncmp(s->url, "https:", 6) || !strncmp(s->url, "HTTPS:", 6)) strcat(l, "[https] ");
        strncat(l, s->name, 128 - strlen(l) - 1);
        if (s->info[0]) {
            strncat(l, "   ", 128 - strlen(l) - 1);
            strncat(l, s->info, 128 - strlen(l) - 1);
        }
        nodes[i].ln_Name = l;
        AddTail(&list, &nodes[i]);
    }
    if (selected >= shown->n) selected = -1;
    if (app.radiowin && g_list)
        GT_SetGadgetAttrs(g_list, app.radiowin, NULL, GTLV_Labels, AWT &list,
                          GTLV_Selected, selected >= 0 ? selected : ~0UL, TAG_DONE);
}

static void show_favourites(void)
{
    struct Node *n;
    shown->n = 0;
    shown->error[0] = 0;
    for (n = app.favs.list.lh_Head; n->ln_Succ && shown->n < RADIO_MAX; n = n->ln_Succ) {
        struct PlItem *f = (struct PlItem *)n;
        struct Station *s = &shown->st[shown->n];
        if (strncmp(f->location, "http", 4)) continue;          /* stations only */
        aw_strlcpy(s->name, f->name[0] ? f->name : f->location, sizeof(s->name));
        aw_strlcpy(s->url, f->location, sizeof(s->url));
        s->info[0] = 0;
        shown->n++;
    }
    selected = -1;
    fill_list();
    set_status(shown->n ? "Your favourite stations" : "No favourite stations yet");
}

static void start(int kind, const char *what)
{
    if (radio_busy()) { set_status("Still searching..."); return; }
    if (!radio_search(kind, what, incoming, FindTask(NULL), 1UL << sig)) { set_status(incoming->error); return; }
    set_status("Searching radio-browser.info...");
}

static void pick_genre(int g)
{
    genre = g;
    if (g == G_FAVOURITES) show_favourites();
    else if (g == 0) start(RADIO_TOP, NULL);
    else start(RADIO_TAG, genre_tag[g]);
}

static void search_text(void)
{
    char *s = (char *)((struct StringInfo *)g_text->SpecialInfo)->Buffer;
    while (*s == ' ') s++;
    if (!*s) { pick_genre(genre); return; }
    start(RADIO_NAME, s);
}

/* the search process has finished */
static void results_in(void)
{
    struct RadioResult *t;
    char msg[80];
    if (!app.radiowin || !radio_take()) return;
    if (incoming->error[0]) { set_status(incoming->error); return; }
    t = shown; shown = incoming; incoming = t;
    selected = -1;
    fill_list();
    sprintf(msg, "%d stations - double-click to play, F for favourite", shown->n);
    set_status(msg);
}

static struct Station *current(void)
{
    return (shown && selected >= 0 && selected < shown->n) ? &shown->st[selected] : NULL;
}

/* index in the playlist, adding the station when it isn't there */
static LONG to_playlist(struct Station *s)
{
    struct PlItem *it = pl_find(&app.pl, s->url);
    if (!it) {
        it = pl_add(&app.pl, s->url, s->name);
        if (!it) return -1;
        app_playlist_changed();
        plwin_update();
    }
    return pl_index(&app.pl, it);
}

static void toggle_fav(struct Station *s)
{
    struct PlItem *f = pl_find(&app.favs, s->url);
    if (f) pl_remove(&app.favs, f);
    else pl_add(&app.favs, s->url, s->name);
    pl_save(&app.favs, FAVS_FILE);
    if (genre == G_FAVOURITES && f) {
        LONG keep = selected;
        show_favourites();
        selected = keep < shown->n ? keep : shown->n - 1;
        fill_list();
    } else
        fill_list();
    set_status(f ? "Removed from favourites" : "Added to favourites");
    app_favs_changed();
}

void radiowin_favs_changed(void)
{
    if (!app.radiowin) return;
    if (genre == G_FAVOURITES) show_favourites();
    else fill_list();
}

BOOL radiowin_open(void)
{
    struct NewGadget ng;
    struct Gadget *g;
    struct TextAttr *ta;
    WORD fh, bh, x0, y0, iw, ih, bw, lvh, gap = 4, lw;

    if (app.radiowin) {
        WindowToFront(app.radiowin);
        ActivateWindow(app.radiowin);
        return TRUE;
    }
    if (sig < 0) sig = AllocSignal(-1);
    if (sig < 0) return FALSE;
#if defined(AW_HAVE_AMISSL) || defined(AW_HAVE_MOSSL)
    {   /* list https:// stations too when AmiSSL (MorphOS: its OpenSSL) is installed */
#ifdef AW_HAVE_MOSSL
        struct Library *m = OpenLibrary((STRPTR)"openssl4.library", 0);
#else
        struct Library *m = OpenLibrary((STRPTR)"amisslmaster.library", 5);
#endif
        radio_https_ok = m != NULL;
        if (m) CloseLibrary(m);
    }
#endif
    if (!shown) shown = AllocVec(sizeof(struct RadioResult), MEMF_PUBLIC | MEMF_CLEAR);
    if (!incoming) incoming = AllocVec(sizeof(struct RadioResult), MEMF_PUBLIC | MEMF_CLEAR);
    if (!nodes) nodes = AllocVec(sizeof(struct Node) * RADIO_MAX, MEMF_PUBLIC | MEMF_CLEAR);
    if (!labels) labels = AllocVec(128 * RADIO_MAX, MEMF_PUBLIC | MEMF_CLEAR);
    if (!shown || !incoming || !nodes || !labels) return FALSE;
    NewList(&list);

    vi = GetVisualInfo(app.scr, TAG_DONE);
    if (!vi) return FALSE;
    ta = app.scr->Font;
    fh = ta->ta_YSize;
    bh = fh + 6;
    iw = 520;
    lvh = (fh + 1) * 14 + 4;
    x0 = app.scr->WBorLeft + 6;
    y0 = app.scr->WBorTop + app.scr->Font->ta_YSize + 1 + 6;
    lw = 8 * 7;                         /* room for the labels on the left */
    bw = (iw - 12 - 2 * gap) / 3;

    g = CreateContext(&glist);
    memset(&ng, 0, sizeof(ng));
    ng.ng_VisualInfo = vi;
    ng.ng_TextAttr = ta;

    /* search box */
    ng.ng_LeftEdge = x0 + lw;
    ng.ng_TopEdge = y0;
    ng.ng_Width = iw - 12 - lw - 90 - gap;
    ng.ng_Height = bh;
    ng.ng_GadgetText = (UBYTE *)"Search";
    ng.ng_Flags = PLACETEXT_LEFT;
    ng.ng_GadgetID = G_TEXT;
    g = g_text = CreateGadget(STRING_KIND, g, &ng, GTST_MaxChars, 60, TAG_DONE);
    ng.ng_LeftEdge = x0 + iw - 12 - 90;
    ng.ng_Width = 90;
    ng.ng_GadgetText = (UBYTE *)"Find";
    ng.ng_Flags = PLACETEXT_IN;
    ng.ng_GadgetID = G_GO;
    g = CreateGadget(BUTTON_KIND, g, &ng, TAG_DONE);

    /* genre */
    ng.ng_LeftEdge = x0 + lw;
    ng.ng_TopEdge += bh + gap;
    ng.ng_Width = iw - 12 - lw;
    ng.ng_GadgetText = (UBYTE *)"Browse";
    ng.ng_Flags = PLACETEXT_LEFT;
    ng.ng_GadgetID = G_GENRE;
    g = g_genre = CreateGadget(CYCLE_KIND, g, &ng, GTCY_Labels, AWT genre_label, GTCY_Active, genre, TAG_DONE);

    /* the stations */
    ng.ng_LeftEdge = x0;
    ng.ng_TopEdge += bh + gap;
    ng.ng_Width = iw - 12;
    ng.ng_Height = lvh;
    ng.ng_GadgetText = NULL;
    ng.ng_GadgetID = G_LIST;
    g = g_list = CreateGadget(LISTVIEW_KIND, g, &ng, GTLV_Labels, AWT &list, GTLV_ShowSelected, 0, TAG_DONE);

    /* buttons */
    ng.ng_TopEdge += lvh + gap;
    ng.ng_Height = bh;
    ng.ng_Width = bw;
    ng.ng_Flags = PLACETEXT_IN;
    ng.ng_GadgetText = (UBYTE *)"Play";
    ng.ng_GadgetID = G_PLAY;
    g = CreateGadget(BUTTON_KIND, g, &ng, TAG_DONE);
    ng.ng_LeftEdge += bw + gap;
    ng.ng_GadgetText = (UBYTE *)"Add to playlist";
    ng.ng_GadgetID = G_ADD;
    g = CreateGadget(BUTTON_KIND, g, &ng, TAG_DONE);
    ng.ng_LeftEdge += bw + gap;
    ng.ng_GadgetText = (UBYTE *)"Favourite on/off";
    ng.ng_GadgetID = G_FAV;
    g = CreateGadget(BUTTON_KIND, g, &ng, TAG_DONE);

    /* status */
    ng.ng_LeftEdge = x0;
    ng.ng_TopEdge += bh + gap;
    ng.ng_Width = iw - 12;
    ng.ng_GadgetText = NULL;
    ng.ng_GadgetID = G_STATUS;
    g = g_status = CreateGadget(TEXT_KIND, g, &ng, GTTX_Text, AWT status, GTTX_Border, TRUE, TAG_DONE);

    if (!g) {
        FreeGadgets(glist); glist = NULL;
        FreeVisualInfo(vi); vi = NULL;
        return FALSE;
    }
    ih = ng.ng_TopEdge + bh + 6 - (app.scr->WBorTop + app.scr->Font->ta_YSize + 1);

    app.radiowin = OpenWindowTags(NULL,
        WA_Left, app.win->LeftEdge + 20,
        WA_Top, app.win->TopEdge + 20,
        WA_InnerWidth, iw,
        WA_InnerHeight, ih,
        WA_Title, AWT "AmiWave Radio Stations",
        WA_PubScreen, AWT app.scr,
        WA_Gadgets, AWT glist,
        WA_DragBar, TRUE,
        WA_DepthGadget, TRUE,
        WA_CloseGadget, TRUE,
        WA_Activate, TRUE,
        WA_SimpleRefresh, TRUE,
        WA_AutoAdjust, TRUE,
        WA_IDCMP, LISTVIEWIDCMP | BUTTONIDCMP | STRINGIDCMP | CYCLEIDCMP | IDCMP_CLOSEWINDOW |
                  IDCMP_REFRESHWINDOW | IDCMP_VANILLAKEY,
        TAG_DONE);
    if (!app.radiowin) {
        FreeGadgets(glist); glist = NULL;
        FreeVisualInfo(vi); vi = NULL;
        return FALSE;
    }
    GT_RefreshWindow(app.radiowin, NULL);
    if (shown->n) fill_list();          /* what was there last time */
    else pick_genre(genre);
    return TRUE;
}

void radiowin_close(void)
{
    if (app.radiowin) {
        CloseWindow(app.radiowin);
        app.radiowin = NULL;
    }
    if (glist) { FreeGadgets(glist); glist = NULL; }
    if (vi) { FreeVisualInfo(vi); vi = NULL; }
    g_text = g_list = g_status = g_genre = NULL;
}

void radiowin_cleanup(void)
{
    radio_stop();
    radiowin_close();
    if (shown) FreeVec(shown);
    if (incoming) FreeVec(incoming);
    if (nodes) FreeVec(nodes);
    if (labels) FreeVec(labels);
    shown = incoming = NULL;
    nodes = NULL;
    labels = NULL;
    if (sig >= 0) FreeSignal(sig);
    sig = -1;
}

void radiowin_handle(ULONG sigs)
{
    struct IntuiMessage *im;
    BOOL close = FALSE;

    if (sig >= 0 && (sigs & (1UL << sig))) results_in();
    if (!app.radiowin) return;
    while (app.radiowin && (im = GT_GetIMsg(app.radiowin->UserPort)) != NULL) {
        ULONG cls = im->Class;
        UWORD code = im->Code;
        ULONG secs = im->Seconds, micros = im->Micros;
        struct Gadget *gad = (struct Gadget *)im->IAddress;
        struct Station *s;
        LONG i;
        GT_ReplyIMsg(im);

        switch (cls) {
        case IDCMP_CLOSEWINDOW: close = TRUE; break;
        case IDCMP_GADGETDOWN:
        case IDCMP_MOUSEMOVE:
            /* a list being scrolled: the main window waits a moment, so
               these come in as they happen and not in jumps */
            app.ui_hold = 8;
            break;
        case IDCMP_REFRESHWINDOW:
            GT_BeginRefresh(app.radiowin);
            GT_EndRefresh(app.radiowin, TRUE);
            break;
        case IDCMP_VANILLAKEY:
            if (code == 27) close = TRUE;
            else if ((code == 'f' || code == 'F') && (s = current())) toggle_fav(s);
            else if ((code == 13) && (s = current()) && (i = to_playlist(s)) >= 0) app_play(i);
            break;
        case IDCMP_GADGETUP:
            switch (gad->GadgetID) {
            case G_TEXT:
                if (code == 0 || code == 13 || code == 10) search_text();
                break;
            case G_GO: search_text(); break;
            case G_GENRE: pick_genre(code); break;
            case G_LIST:
                selected = code;
                if ((LONG)code == last_click && DoubleClick(last_secs, last_micros, secs, micros)) {
                    if ((s = current()) && (i = to_playlist(s)) >= 0) app_play(i);
                    last_click = -1;
                } else {
                    last_click = code;
                    last_secs = secs;
                    last_micros = micros;
                }
                break;
            case G_PLAY:
                if ((s = current()) && (i = to_playlist(s)) >= 0) app_play(i);
                else DisplayBeep(app.scr);
                break;
            case G_ADD:
                if ((s = current())) {
                    BOOL had = pl_find(&app.pl, s->url) != NULL;
                    to_playlist(s);
                    set_status(had ? "Already in the playlist" : "Added to the playlist");
                } else DisplayBeep(app.scr);
                break;
            case G_FAV:
                if ((s = current())) toggle_fav(s);
                else DisplayBeep(app.scr);
                break;
            }
            break;
        }
    }
    if (close) radiowin_close();
}
