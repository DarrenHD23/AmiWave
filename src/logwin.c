/*
 * AmiWave - the log window (Settings > Show log window)
 *
 * The lines that go to T:AmiWave.log (AHI restarts, where the DSP's
 * buffers are, a crash report) and AmiWave's debug lines, as they happen,
 * in an ordinary window: drag it, size it, and Settings > Snapshot
 * windows keeps where it is (ENV:AmiWave/LogWindow.win). The last
 * LW_LINES lines are kept from the start, shown or not, so opening the
 * window later still shows what happened. Any task may add a line; the
 * GUI draws them.
 */
#include "platform.h"
#include <exec/types.h>
#include <exec/memory.h>
#include <exec/semaphores.h>
#include <intuition/intuition.h>
#include <devices/inputevent.h>
#include <dos/var.h>

#include <proto/exec.h>
#include <proto/intuition.h>
#include <proto/graphics.h>
#include <proto/dos.h>

#include <string.h>
#include <stdio.h>
#include <stdlib.h>

#include "app.h"

#define LW_LINES 300
#define LW_COLS  160

static char lines[LW_LINES][LW_COLS];
static int head, count;                 /* the next line written; lines kept */
static char partial[LW_COLS];           /* a line not ended with \n yet */
static int plen;
static struct SignalSemaphore lock;
static int inited;
static struct Task *gui_task;
static BYTE line_sig = -1;
static volatile int dirty;

static struct Window *win;
static int scroll;                      /* lines up from the newest */

void logwin_init(void)
{
    if (inited) return;
    InitSemaphore(&lock);
    gui_task = FindTask(NULL);
    line_sig = AllocSignal(-1);
    inited = 1;
}

static void add_line(const char *s, int n)
{
    if (n >= LW_COLS) n = LW_COLS - 1;
    memcpy(lines[head], s, n);
    lines[head][n] = 0;
    head = (head + 1) % LW_LINES;
    if (count < LW_LINES) count++;
}

void aw_logwin_put(const char *s)
{
    if (!inited) return;
    ObtainSemaphore(&lock);
    for (; *s; s++) {
        if (*s == '\n') { add_line(partial, plen); plen = 0; }
        else if (*s == '\t') { if (plen < LW_COLS - 4) { memset(partial + plen, ' ', 4); plen += 4; } }
        else if ((unsigned char)*s >= 32 && plen < LW_COLS - 1) partial[plen++] = *s;
    }
    dirty = 1;
    ReleaseSemaphore(&lock);
    if (win && line_sig >= 0 && gui_task) Signal(gui_task, 1UL << line_sig);
}

BOOL aw_logwin_is_open(void) { return win != NULL; }

ULONG logwin_sigmask(void)
{
    ULONG m = 0;
    if (win) m |= 1UL << win->UserPort->mp_SigBit;
    if (win && line_sig >= 0) m |= 1UL << line_sig;
    return m;
}

static void draw(void)
{
    struct RastPort *rp;
    WORD x0, y0, x1, y1, fh, base, rows, i;
    if (!win) return;
    rp = win->RPort;
    x0 = win->BorderLeft;
    y0 = win->BorderTop;
    x1 = win->Width - win->BorderRight - 1;
    y1 = win->Height - win->BorderBottom - 1;
    if (x1 <= x0 || y1 <= y0) return;
    fh = rp->TxHeight;
    base = rp->TxBaseline;
    rows = (y1 - y0 + 1 - 4) / fh;
    SetAPen(rp, 0);
    RectFill(rp, x0, y0, x1, y1);
    SetAPen(rp, 1);
    SetBPen(rp, 0);
    SetDrMd(rp, JAM1);
    ObtainSemaphore(&lock);
    if (scroll > count - rows) scroll = count - rows;
    if (scroll < 0) scroll = 0;
    for (i = 0; i < rows; i++) {
        int k = count - scroll - rows + i;          /* oldest shown first */
        const char *t;
        struct TextExtent te;
        LONG n, fit;
        if (k < 0 || k >= count) continue;
        t = lines[(head - count + k + LW_LINES) % LW_LINES];
        n = (LONG)strlen(t);
        fit = TextFit(rp, (STRPTR)t, n, &te, NULL, 1, x1 - x0 - 6, fh + 1);
        Move(rp, x0 + 4, y0 + 2 + i * fh + base);
        Text(rp, (STRPTR)t, fit);
    }
    dirty = 0;
    ReleaseSemaphore(&lock);
}

BOOL logwin_open(void)
{
    WORD x = 0, y = 20, w = 640, h = 180;
    char v[48];
    if (!inited) logwin_init();
    if (win) { WindowToFront(win); return TRUE; }
    if (!app.scr) return FALSE;
    if (GetVar((STRPTR)"AmiWave/LogWindow.win", (STRPTR)v, sizeof(v), 0) > 0) {
        int a, b, c, d;
        if (sscanf(v, "%d %d %d %d", &a, &b, &c, &d) == 4 && c >= 120 && d >= 50) { x = a; y = b; w = c; h = d; }
    } else if (app.win) {
        x = app.win->LeftEdge;
        y = app.win->TopEdge + app.win->Height + 4;
    }
    if (w > app.scr->Width) w = app.scr->Width;
    if (h > app.scr->Height) h = app.scr->Height;
    if (x + w > app.scr->Width) x = app.scr->Width - w;
    if (y + h > app.scr->Height) y = app.scr->Height - h;
    if (x < 0) x = 0;
    if (y < 0) y = 0;
    scroll = 0;
    win = OpenWindowTags(NULL,
        WA_Left, x, WA_Top, y, WA_Width, w, WA_Height, h,
        WA_Title, AWT "AmiWave log",
        WA_PubScreen, AWT app.scr,
        WA_DragBar, TRUE,
        WA_DepthGadget, TRUE,
        WA_CloseGadget, TRUE,
        WA_SizeGadget, TRUE,
        WA_SizeBBottom, TRUE,
        WA_MinWidth, 160,
        WA_MinHeight, 60,
        WA_MaxWidth, -1,
        WA_MaxHeight, -1,
        WA_SimpleRefresh, TRUE,
        WA_AutoAdjust, TRUE,
        WA_NoCareRefresh, FALSE,
        WA_IDCMP, IDCMP_CLOSEWINDOW | IDCMP_REFRESHWINDOW | IDCMP_NEWSIZE | IDCMP_RAWKEY,
        TAG_DONE);
    if (!win) return FALSE;
    draw();
    return TRUE;
}

void logwin_close(void)
{
    if (!win) return;
    CloseWindow(win);
    win = NULL;
}

/* "x y w h" for Snapshot windows, or FALSE when it isn't open */
BOOL logwin_box(char *out)
{
    if (!win) return FALSE;
    sprintf(out, "%d %d %d %d", win->LeftEdge, win->TopEdge, win->Width, win->Height);
    return TRUE;
}

/* TRUE when the window was closed with its close gadget */
BOOL logwin_handle(ULONG sigs)
{
    struct IntuiMessage *im;
    BOOL closed = FALSE, redraw = FALSE;
    if (!win) return FALSE;
    if (line_sig >= 0 && (sigs & (1UL << line_sig))) redraw = TRUE;
    while (win && (im = (struct IntuiMessage *)GetMsg(win->UserPort)) != NULL) {
        ULONG cls = im->Class;
        UWORD code = im->Code;
        ReplyMsg((struct Message *)im);
        switch (cls) {
        case IDCMP_CLOSEWINDOW: closed = TRUE; break;
        case IDCMP_REFRESHWINDOW:
            BeginRefresh(win);
            EndRefresh(win, TRUE);
            redraw = TRUE;
            break;
        case IDCMP_NEWSIZE: redraw = TRUE; break;
        case IDCMP_RAWKEY: {
            int page = (win->Height - win->BorderTop - win->BorderBottom) / (win->RPort->TxHeight ? win->RPort->TxHeight : 8) - 1;
            if (page < 1) page = 1;
            if (code == 0x4C) scroll++;                     /* cursor up */
            else if (code == 0x4D) scroll--;                /* cursor down */
            else if (code == 0x7A) scroll += 3;             /* mouse wheel (NM_WHEEL_UP) */
            else if (code == 0x7B) scroll -= 3;
            else if (code == 0x48) scroll += page;          /* page up/down (A1200-style keys) */
            else if (code == 0x49) scroll -= page;
            else if (code == 0x45) { closed = TRUE; break; }   /* Esc */
            else break;
            redraw = TRUE;
            break;
        }
        }
    }
    if (closed) { logwin_close(); return TRUE; }
    if (redraw || dirty) draw();
    return FALSE;
}
