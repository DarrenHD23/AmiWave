/*
 * AmiWave - application state shared by the main window and the
 * playlist window
 */
#ifndef AW_APP_H
#define AW_APP_H

#include <exec/types.h>
#include <intuition/intuition.h>
#include "shared.h"
#include "playlist.h"

enum { WS_BORDERLESS = 0, WS_STANDARD = 1 };

struct App {
    struct PlayerShared ps;
    struct Playlist pl;
    struct Playlist favs;
    LONG   cur;               /* playing / selected playlist index, -1 none */
    int    theme;
    int    mode;
    int    volume;            /* 0..64 */
    int    decoder;           /* DEC_AUTO, DEC_68K, DEC_PPC */
    int    dspvis;            /* use the DSP3210 for the visualiser */
    int    winstyle;          /* WS_BORDERLESS or WS_STANDARD */
    int    hq;                /* smooth 32-bit drawing on RTG screens */
    int    visoff;            /* no visualiser at all (saves CPU)     */
    int    slowfps;           /* 12 frames a second instead of 25     */
    int    ppcgfx;            /* smooth drawing on the PowerPC (WarpOS) */
    int    direct;            /* write pixels straight into the screen  */
    int    armgfx;            /* smooth drawing on the ZZ9000's ARM     */
    int    timings;           /* draw / copy / fft times in the status line */
    struct Screen *scr;
    struct Window *win;       /* main window */
    struct Window *plwin;     /* playlist window, NULL when closed */
    struct Window *radiowin;  /* radio station window, NULL when closed */
    char   skin[48];          /* Winamp skin in PROGDIR:skins, "" for none */
    int    skin_scale;        /* the size in halves: 2, 3 (1.5x) or 4 (2x) */
    int    skin_eq, skin_pl;  /* the skin shows its equaliser / playlist */
    int    shuffle, repeat;
    int    ui_hold;           /* ticks to leave the visualiser alone while a list scrolls */
};

extern struct App app;

#define FAVS_FILE     "PROGDIR:AmiWave-Favorites.m3u"
#define PLAYLIST_FILE "PROGDIR:AmiWave.m3u"
#define PREFS_DIR     "ENVARC:AmiWave"          /* not in AmiWave's drawer: kept when that is replaced */
#define PREFS_FILE    PREFS_DIR "/AmiWave.prefs"
#define OLD_PREFS_FILE "PROGDIR:AmiWave.prefs"  /* before 1.4; still read, and written without ENVARC: */
#define PREFS_MAX     2048

/* main.c */
void app_play(LONG index);
void app_stop(void);
void app_playlist_changed(void);   /* redraw / fix cur after edits */
void app_mhi_env_changed(void);    /* DSP3210MPEG or MHIMDEV were changed */
void app_favs_changed(void);       /* the favourites changed elsewhere */

/* plwin.c */
BOOL  plwin_open(void);
void  plwin_close(void);
void  plwin_handle(void);          /* call when its signal arrives */
ULONG plwin_sigmask(void);
void  plwin_update(void);          /* list or current item changed */
void  plwin_cleanup(void);         /* free the file requester etc. */
void  plwin_add_files(void);       /* file requester, adds to the playlist */
void  plwin_remove(LONG index);     /* removes an entry (stops it if it plays) */

/* logwin.c: the log window */
void  logwin_init(void);
BOOL  logwin_open(void);
void  logwin_close(void);
BOOL  logwin_handle(ULONG sigs);         /* TRUE: closed with its gadget */
ULONG logwin_sigmask(void);
BOOL  logwin_box(char *out);

/* envwin.c: the ENV: variables AmiWave uses, to set or save */
BOOL  envwin_open(void);
void  envwin_close(void);
void  envwin_handle(void);
ULONG envwin_sigmask(void);

/* radiowin.c */
BOOL  radiowin_open(void);
void  radiowin_close(void);
void  radiowin_handle(ULONG sigs);  /* its window or its search finished */
ULONG radiowin_sigmask(void);
void  radiowin_favs_changed(void);
void  radiowin_cleanup(void);       /* stops a search, frees everything */

#endif
