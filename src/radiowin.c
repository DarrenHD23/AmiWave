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
#include <devices/clipboard.h>

#include <proto/exec.h>
#include <proto/intuition.h>
#include <proto/gadtools.h>
#include <proto/graphics.h>
#include <proto/dos.h>
#include <clib/alib_protos.h>

#include <string.h>
#include <stdio.h>

#include "app.h"
#include "radio.h"

enum { G_TEXT = 1, G_GO, G_GENRE, G_LIST, G_PLAY, G_ADD, G_FAV, G_STATUS, G_RECENT, G_COPY };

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
static WORD win_w, win_h;           /* the inner size, kept while AmiWave runs */
static WORD win_x, win_y;
static char text_keep[64];          /* the search box, across a resize */

/* ---- recent searches: the last 10, newest first, kept in a file ---- */
#define RECENT_FILE "PROGDIR:AmiWave-Searches.txt"
#define NRECENT 10
static char recent[NRECENT][61];
static int nrecent, recent_loaded;
static struct Gadget *g_recent;
static const char *recent_btn;      /* the button's text */

/* the drop-down: a small borderless window with a list, under the button */
static struct Window *popwin;
static struct Gadget *popglist;
static struct List poplist;
static struct Node popnodes[NRECENT];

static void recent_labels(void)
{
    recent_btn = nrecent ? "Choose a recent search  \xbb" : "No searches yet";
}

/* the text on the drop-down button (its own label sits to the left) */
static void recent_face(void)
{
    struct RastPort *rp;
    WORD tw, tx, ty;
    if (!app.radiowin || !g_recent) return;
    rp = app.radiowin->RPort;
    SetFont(rp, app.radiowin->IFont);
    SetAPen(rp, 0);
    RectFill(rp, g_recent->LeftEdge + 2, g_recent->TopEdge + 1,
             g_recent->LeftEdge + g_recent->Width - 3, g_recent->TopEdge + g_recent->Height - 2);
    tw = TextLength(rp, (STRPTR)recent_btn, strlen(recent_btn));
    tx = g_recent->LeftEdge + 8;
    if (tw > g_recent->Width - 16) tw = g_recent->Width - 16;
    ty = g_recent->TopEdge + (g_recent->Height - rp->TxHeight) / 2 + rp->TxBaseline;
    SetAPen(rp, 1);
    SetDrMd(rp, JAM1);
    Move(rp, tx, ty);
    Text(rp, (STRPTR)recent_btn, TextFit(rp, (STRPTR)recent_btn, strlen(recent_btn), &(struct TextExtent){0}, NULL, 1, g_recent->Width - 16, 100));
}

static void recent_load(void)
{
    BPTR fh;
    char line[80];
    recent_loaded = 1;
    nrecent = 0;
    fh = Open((STRPTR)RECENT_FILE, MODE_OLDFILE);
    if (fh) {
        while (nrecent < NRECENT && FGets(fh, (STRPTR)line, sizeof(line))) {
            char *e = line + strlen(line);
            while (e > line && (e[-1] == '\n' || e[-1] == '\r' || e[-1] == ' ')) *--e = 0;
            if (line[0]) aw_strlcpy(recent[nrecent++], line, sizeof(recent[0]));
        }
        Close(fh);
    }
    recent_labels();
}

static void recent_save(void)
{
    BPTR fh = Open((STRPTR)RECENT_FILE, MODE_NEWFILE);
    int i;
    if (!fh) return;
    for (i = 0; i < nrecent; i++) { FPuts(fh, (STRPTR)recent[i]); FPuts(fh, (STRPTR)"\n"); }
    Close(fh);
}

static int same_text(const char *a, const char *b)
{
    for (; *a && *b; a++, b++)
        if ((*a | 32) != (*b | 32) && !(*a == *b)) return 0;
    return *a == *b;
}

/* puts a search at the top of the list (moving it there if it was in it) */
static void recent_add(const char *what)
{
    int i, j;
    if (!what[0]) return;
    for (i = 0; i < nrecent; i++) if (same_text(recent[i], what)) break;
    if (i == nrecent) { if (nrecent < NRECENT) nrecent++; i = nrecent - 1; }
    for (j = i; j > 0; j--) memcpy(recent[j], recent[j - 1], sizeof(recent[0]));
    aw_strlcpy(recent[0], what, sizeof(recent[0]));
    recent_save();
    recent_labels();
    recent_face();
}

ULONG radiowin_sigmask(void)
{
    ULONG m = sig >= 0 ? 1UL << sig : 0;
    if (app.radiowin) m |= 1UL << app.radiowin->UserPort->mp_SigBit;
    if (popwin) m |= 1UL << popwin->UserPort->mp_SigBit;
    return m;
}

static void pop_close(void)
{
    if (popwin) { CloseWindow(popwin); popwin = NULL; }
    if (popglist) { FreeGadgets(popglist); popglist = NULL; }
}

/* opens the list of recent searches under the button */
static void pop_open(void)
{
    struct NewGadget ng;
    struct Gadget *g;
    struct Window *w = app.radiowin;
    WORD fh = app.scr->Font->ta_YSize, rows, lh, i;
    if (popwin || !w || !g_recent) return;
    if (!nrecent) { DisplayBeep(app.scr); return; }
    NewList(&poplist);
    for (i = 0; i < nrecent; i++) {
        popnodes[i].ln_Name = recent[i];
        AddTail(&poplist, &popnodes[i]);
    }
    rows = nrecent;
    lh = rows * (fh + 1) + 4;
    g = CreateContext(&popglist);
    memset(&ng, 0, sizeof(ng));
    ng.ng_VisualInfo = vi;
    ng.ng_TextAttr = app.scr->Font;
    ng.ng_LeftEdge = 0;
    ng.ng_TopEdge = 0;
    ng.ng_Width = g_recent->Width;
    ng.ng_Height = lh;
    ng.ng_GadgetID = 1;
    g = CreateGadget(LISTVIEW_KIND, g, &ng, GTLV_Labels, AWT &poplist, TAG_DONE);
    if (!g) { pop_close(); return; }
    popwin = OpenWindowTags(NULL,
        WA_Left, w->LeftEdge + g_recent->LeftEdge,
        WA_Top, w->TopEdge + g_recent->TopEdge + g_recent->Height,
        WA_Width, g_recent->Width,
        WA_Height, lh,
        WA_PubScreen, AWT app.scr,
        WA_Gadgets, AWT popglist,
        WA_Borderless, TRUE,
        WA_Activate, TRUE,
        WA_RMBTrap, TRUE,
        WA_SimpleRefresh, TRUE,
        WA_AutoAdjust, TRUE,
        WA_IDCMP, LISTVIEWIDCMP | IDCMP_INACTIVEWINDOW | IDCMP_VANILLAKEY | IDCMP_REFRESHWINDOW,
        TAG_DONE);
    if (!popwin) { pop_close(); return; }
    GT_RefreshWindow(popwin, NULL);
}

static void search_text(void);

/* a search picked from the drop-down: into the box, and search again */
static void use_recent(int k)
{
    char what[61];
    if (k < 0 || k >= nrecent || !g_text || !app.radiowin) return;
    aw_strlcpy(what, recent[k], sizeof(what));
    GT_SetGadgetAttrs(g_text, app.radiowin, NULL, GTST_String, AWT what, TAG_DONE);
    search_text();                      /* moves it to the top of the list */
}

static void pop_handle(void)
{
    struct IntuiMessage *im;
    int pick = -1, done = 0;
    while (popwin && (im = GT_GetIMsg(popwin->UserPort)) != NULL) {
        ULONG cls = im->Class;
        UWORD code = im->Code;
        GT_ReplyIMsg(im);
        if (cls == IDCMP_GADGETUP) { pick = code; done = 1; }
        else if (cls == IDCMP_INACTIVEWINDOW) done = 1;
        else if (cls == IDCMP_VANILLAKEY && code == 27) done = 1;
        else if (cls == IDCMP_REFRESHWINDOW) { GT_BeginRefresh(popwin); GT_EndRefresh(popwin, TRUE); }
    }
    if (done) {
        pop_close();
        if (app.radiowin) ActivateWindow(app.radiowin);
        if (pick >= 0) use_recent(pick);
    }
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
    recent_add(s);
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

/* puts the station's stream address on the clipboard (unit 0), as text
   any program can paste */
static void copy_link(struct Station *s)
{
    struct MsgPort *port = CreateMsgPort();
    struct IOClipReq *io = NULL;
    ULONG len = strlen(s->url), pad = len & 1, total = 12 + 8 + len + pad;
    UBYTE *buf = NULL;
    BOOL ok = FALSE;
    if (port) io = (struct IOClipReq *)CreateIORequest(port, sizeof(struct IOClipReq));
    if (io) buf = AllocVec(total, MEMF_PUBLIC | MEMF_CLEAR);
    if (buf && OpenDevice((STRPTR)"clipboard.device", 0, (struct IORequest *)io, 0) == 0) {
        /* IFF FTXT: FORM <size> FTXT CHRS <size> text [pad] */
        ULONG form = total - 8;
        CopyMem("FORM", buf, 4);
        buf[4] = form >> 24; buf[5] = form >> 16; buf[6] = form >> 8; buf[7] = form;
        CopyMem("FTXTCHRS", buf + 8, 8);
        buf[16] = len >> 24; buf[17] = len >> 16; buf[18] = len >> 8; buf[19] = len;
        CopyMem(s->url, buf + 20, len);
        io->io_Offset = 0;
        io->io_Error = 0;
        io->io_ClipID = 0;
        io->io_Command = CMD_WRITE;
        io->io_Data = (STRPTR)buf;
        io->io_Length = total;
        if (DoIO((struct IORequest *)io) == 0) {
            io->io_Command = CMD_UPDATE;
            ok = DoIO((struct IORequest *)io) == 0;
        }
        CloseDevice((struct IORequest *)io);
    }
    if (buf) FreeVec(buf);
    if (io) DeleteIORequest((struct IORequest *)io);
    if (port) DeleteMsgPort(port);
    set_status(ok ? "Link copied - paste it anywhere" : "Couldn't use the clipboard");
}

void radiowin_favs_changed(void)
{
    if (!app.radiowin) return;
    if (genre == G_FAVOURITES) show_favourites();
    else fill_list();
}

/* the gadgets for an inner size of iw x ih; the list takes what is left.
   *min_h is set to the height it needs with a short list, for the window's minimum. */
static struct Gadget *make_gadgets(WORD iw, WORD ih, WORD *min_h)
{
    struct NewGadget ng;
    struct Gadget *g;
    struct TextAttr *ta = app.scr->Font;
    WORD fh = ta->ta_YSize, bh = fh + 6, gap = 4, lw = 8 * 7, bw, lvh;
    WORD x0 = app.scr->WBorLeft + 6;
    WORD y0 = app.scr->WBorTop + app.scr->Font->ta_YSize + 1 + 6;
    WORD fixed = 6 + 3 * (bh + gap) + gap + 2 * (bh + gap) + 6;   /* all but the list */

    lvh = ih - fixed;
    if (lvh < (fh + 1) * 3 + 4) lvh = (fh + 1) * 3 + 4;
    if (min_h) *min_h = fixed + (fh + 1) * 3 + 4;
    bw = (iw - 12 - 3 * gap) / 4;

    glist = NULL;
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
    g = g_text = CreateGadget(STRING_KIND, g, &ng, GTST_MaxChars, 60, GTST_String, AWT text_keep, TAG_DONE);
    ng.ng_LeftEdge = x0 + iw - 12 - 90;
    ng.ng_Width = 90;
    ng.ng_GadgetText = (UBYTE *)"Find";
    ng.ng_Flags = PLACETEXT_IN;
    ng.ng_GadgetID = G_GO;
    g = CreateGadget(BUTTON_KIND, g, &ng, TAG_DONE);

    /* the last searches: a button that drops down a list of them */
    ng.ng_LeftEdge = x0 + lw;
    ng.ng_TopEdge += bh + gap;
    ng.ng_Width = iw - 12 - lw;
    ng.ng_GadgetText = (UBYTE *)"Recent";
    ng.ng_Flags = PLACETEXT_LEFT;
    ng.ng_GadgetID = G_RECENT;
    g = g_recent = CreateGadget(BUTTON_KIND, g, &ng, TAG_DONE);
    ng.ng_Flags = PLACETEXT_LEFT;

    /* genre */
    ng.ng_TopEdge += bh + gap;
    ng.ng_GadgetText = (UBYTE *)"Browse";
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
    ng.ng_LeftEdge += bw + gap;
    ng.ng_Width = x0 + iw - 12 - ng.ng_LeftEdge;    /* the last one takes what is left */
    ng.ng_GadgetText = (UBYTE *)"Copy link";
    ng.ng_GadgetID = G_COPY;
    g = CreateGadget(BUTTON_KIND, g, &ng, TAG_DONE);

    /* status */
    ng.ng_LeftEdge = x0;
    ng.ng_TopEdge += bh + gap;
    ng.ng_Width = iw - 12;
    ng.ng_GadgetText = NULL;
    ng.ng_GadgetID = G_STATUS;
    g = g_status = CreateGadget(TEXT_KIND, g, &ng, GTTX_Text, AWT status, GTTX_Border, TRUE, TAG_DONE);

    if (!g) { FreeGadgets(glist); glist = NULL; }
    return glist;
}

/* the window was resized: new gadgets for the new size */
static void relayout(void)
{
    struct Window *w = app.radiowin;
    WORD iw = w->Width - w->BorderLeft - w->BorderRight;
    WORD ih = w->Height - w->BorderTop - w->BorderBottom;
    if (iw == win_w && ih == win_h) return;
    if (g_text) aw_strlcpy(text_keep, (char *)((struct StringInfo *)g_text->SpecialInfo)->Buffer, sizeof(text_keep));
    RemoveGList(w, glist, -1);
    FreeGadgets(glist);
    glist = NULL;
    g_text = g_list = g_status = g_genre = g_recent = NULL;
    win_w = iw;
    win_h = ih;
    SetAPen(w->RPort, 0);
    RectFill(w->RPort, w->BorderLeft, w->BorderTop, w->Width - w->BorderRight - 1, w->Height - w->BorderBottom - 1);
    if (make_gadgets(iw, ih, NULL)) {
        AddGList(w, glist, ~0, -1, NULL);
        RefreshGList(glist, w, NULL, -1);
        GT_RefreshWindow(w, NULL);
        fill_list();
    }
    RefreshWindowFrame(w);
}

BOOL radiowin_open(void)
{
    WORD iw, ih, min_h, fh;
    WORD top_h;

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
    if (!recent_loaded) recent_load();
    NewList(&list);

    vi = GetVisualInfo(app.scr, TAG_DONE);
    if (!vi) return FALSE;
    fh = app.scr->Font->ta_YSize;
    top_h = app.scr->WBorTop + fh + 1;
    /* the size it had last time, or 520 wide with 14 stations showing,
       smaller if the screen is */
    iw = win_w ? win_w : 520;
    if (win_h) ih = win_h;
    else {
        make_gadgets(iw, 0, &min_h);
        if (glist) { FreeGadgets(glist); glist = NULL; }
        ih = min_h + (fh + 1) * 11;
    }
    if (iw > app.scr->Width - 20) iw = app.scr->Width - 20;
    if (ih > app.scr->Height - top_h - 20) ih = app.scr->Height - top_h - 20;
    if (!make_gadgets(iw, ih, &min_h)) {
        FreeVisualInfo(vi); vi = NULL;
        return FALSE;
    }
    win_w = iw;
    win_h = ih;

    {
        /* beside the main window if the screen has room: right, left,
           below or above it, in that order; else a little in from it */
        struct Window *m = app.win;
        WORD ow = iw + app.scr->WBorLeft + app.scr->WBorRight + 18;          /* with the size gadget */
        WORD oh = ih + top_h + app.scr->WBorBottom + 10;
        WORD sw = app.scr->Width, sh = app.scr->Height, gap = 4;
        WORD bar = app.scr->BarHeight + 1;
        win_x = m->LeftEdge + 20;
        win_y = m->TopEdge + 20;
        if (m->LeftEdge + m->Width + gap + ow <= sw) {
            win_x = m->LeftEdge + m->Width + gap;
            win_y = m->TopEdge;
        } else if (m->LeftEdge - gap - ow >= 0) {
            win_x = m->LeftEdge - gap - ow;
            win_y = m->TopEdge;
        } else if (m->TopEdge + m->Height + gap + oh <= sh) {
            win_x = m->LeftEdge;
            win_y = m->TopEdge + m->Height + gap;
        } else if (m->TopEdge - gap - oh >= bar) {
            win_x = m->LeftEdge;
            win_y = m->TopEdge - gap - oh;
        }
        if (win_y + oh > sh) win_y = sh - oh;
        if (win_x + ow > sw) win_x = sw - ow;
        if (win_y < bar) win_y = bar;
        if (win_x < 0) win_x = 0;
    }
    app.radiowin = OpenWindowTags(NULL,
        WA_Left, win_x,
        WA_Top, win_y,
        WA_InnerWidth, iw,
        WA_InnerHeight, ih,
        WA_Title, AWT "AmiWave Radio Stations",
        WA_PubScreen, AWT app.scr,
        WA_Gadgets, AWT glist,
        WA_DragBar, TRUE,
        WA_DepthGadget, TRUE,
        WA_CloseGadget, TRUE,
        WA_SizeGadget, TRUE,
        WA_SizeBBottom, TRUE,
        WA_MinWidth, 440,          /* four buttons with their words */
        WA_MinHeight, min_h + top_h + app.scr->WBorBottom + 10,
        WA_MaxWidth, -1,
        WA_MaxHeight, -1,
        WA_Activate, TRUE,
        WA_SimpleRefresh, TRUE,
        WA_AutoAdjust, TRUE,
        WA_IDCMP, LISTVIEWIDCMP | BUTTONIDCMP | STRINGIDCMP | CYCLEIDCMP | IDCMP_CLOSEWINDOW |
                  IDCMP_REFRESHWINDOW | IDCMP_VANILLAKEY | IDCMP_NEWSIZE,
        TAG_DONE);
    if (!app.radiowin) {
        FreeGadgets(glist); glist = NULL;
        FreeVisualInfo(vi); vi = NULL;
        return FALSE;
    }
    /* the window may have come out smaller than asked (a small screen) */
    if (app.radiowin->Width - app.radiowin->BorderLeft - app.radiowin->BorderRight != iw ||
        app.radiowin->Height - app.radiowin->BorderTop - app.radiowin->BorderBottom != ih) {
        win_w = win_h = -1;
        relayout();
    }
    GT_RefreshWindow(app.radiowin, NULL);
    recent_face();
    if (shown->n) fill_list();          /* what was there last time */
    else pick_genre(genre);
    return TRUE;
}

void radiowin_close(void)
{
    pop_close();
    if (app.radiowin) {
        if (g_text) aw_strlcpy(text_keep, (char *)((struct StringInfo *)g_text->SpecialInfo)->Buffer, sizeof(text_keep));
        CloseWindow(app.radiowin);
        app.radiowin = NULL;
    }
    if (glist) { FreeGadgets(glist); glist = NULL; }
    if (vi) { FreeVisualInfo(vi); vi = NULL; }
    g_text = g_list = g_status = g_genre = g_recent = NULL;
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
    if (popwin) pop_handle();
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
            recent_face();
            break;
        case IDCMP_NEWSIZE:
            pop_close();
            relayout();
            recent_face();
            break;
        case IDCMP_VANILLAKEY:
            if (code == 27) close = TRUE;
            else if ((code == 'f' || code == 'F') && (s = current())) toggle_fav(s);
            else if ((code == 'c' || code == 'C') && (s = current())) copy_link(s);
            else if ((code == 13) && (s = current()) && (i = to_playlist(s)) >= 0) app_play(i);
            break;
        case IDCMP_GADGETUP:
            switch (gad->GadgetID) {
            case G_TEXT:
                if (code == 0 || code == 13 || code == 10) search_text();
                break;
            case G_GO: search_text(); break;
            case G_GENRE: pick_genre(code); break;
            case G_RECENT:
                recent_face();          /* the press drew over its text */
                pop_open();
                break;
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
            case G_COPY:
                if ((s = current())) copy_link(s);
                else DisplayBeep(app.scr);
                break;
            }
            break;
        }
    }
    if (close) radiowin_close();
}
