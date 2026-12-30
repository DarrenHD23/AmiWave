/*
 * AmiWave for Windows, macOS, Android and iOS (SDL2)
 *
 * The same decoder (libmad), renderer (hqrender.c, rgbgfx.c), visualisers
 * (vis.c, viz.c) and Winamp skins (skin.c, skinwin.c) as the Amiga
 * versions, with the window, sound, network and files done through SDL2
 * and libcurl.
 */
#ifndef AW_DESKTOP_H
#define AW_DESKTOP_H

#include <stddef.h>
#include <stdint.h>
#include "SDL.h"
#include "mp3info.h"

#define AW_VERSION "1.3"
#define AW_STR 256

/* ---- text (dtext.c) ---------------------------------------------------- */

/* UTF-8 to the Latin-1 the fonts have (other letters spelt in Latin) */
void aw_utf8_to_latin1(char *dst, const unsigned char *src, long len, long dsize);
int  aw_looks_utf8(const unsigned char *s, long len);
/* Latin-1 to UTF-8 (for the system: file names, window titles) */
void aw_latin1_to_utf8(char *dst, const char *src, long dsize);
void aw_strlcpy(char *dst, const char *src, long size);
void aw_trim(char *s);
int  aw_strnicmp(const char *a, const char *b, int n);
const char *aw_stristr(const char *h, const char *n);
const char *aw_display_name(const char *location);

/* ---- sources: files and http(s) streams (dsource.c) -------------------- */

struct DSource {
    int   is_net;
    SDL_RWops *f;
    long  audio_start, audio_end;
    struct Mp3Info mi;
    int   seekable;

    /* network: a ring buffer that a curl thread fills */
    SDL_Thread *thread;
    SDL_mutex *lock;
    SDL_cond *cond;
    unsigned char *ring;
    long  rsize, rhead, rcount;
    volatile int stop;          /* set: the thread lets go */
    int   eof, err;             /* the thread finished (err: with an error) */
    char  url[1024];

    /* ICY metadata */
    long  metaint, metaleft;
    int   metastate;
    long  metalen, metapos;
    char  metabuf[4096 + 16];

    /* what we know: Latin-1 */
    char  station[128];
    char  title[AW_STR];
    char  artist[AW_STR];
    int   info_changed;
    unsigned long bitrate;      /* icy-br, kbit/s; 0 unknown */
    char  error[256];
};

int  dsrc_open(struct DSource *s, const char *location, volatile int *abort_flag);
/* >0 bytes, 0 end, -1 error, -2 interrupted */
long dsrc_read(struct DSource *s, unsigned char *buf, long len, volatile int *abort_flag);
int  dsrc_seek(struct DSource *s, int permille);
long dsrc_buffered(struct DSource *s);
void dsrc_close(struct DSource *s);
/* a whole http(s) body into memory (radio directory); malloc'ed, or NULL */
char *aw_http_get(const char *url, long *len);

/* ---- the player (dplayer.c) -------------------------------------------- */

enum { PS_STOPPED, PS_CONNECTING, PS_BUFFERING, PS_PLAYING, PS_PAUSED, PS_ERROR };

#define VIS_RING 16384          /* recent mono samples for the visualiser */

struct DPlayerState {
    int   state;
    int   finished;             /* the track played to its end (state STOPPED) */
    char  title[AW_STR], artist[AW_STR], message[AW_STR];
    unsigned long rate, bitrate;
    unsigned long elapsed_ms, duration_ms;
    int   seekable, stream;
    unsigned long seq;          /* moves when anything above changes */
    long  net_kb;
    int   dec_pct;              /* decoding share of one core, % */
};

void player_init(void);
void player_quit(void);
void player_play(const char *location);
void player_stop(void);
void player_pause(int on);
void player_seek(int permille);
void player_volume(int v);      /* 0..64 */
/* equaliser: on, -12..12 dB for 10 bands, preamp */
void player_eq(int on, const signed char *bands, int pre);
void player_get(struct DPlayerState *st);
/* the 256 mono samples playing now; returns 0 when nothing plays */
int  player_vis(short *out256);

/* ---- radio-browser.info (dradio.c) ------------------------------------- */

struct Station { char name[96]; char url[512]; int bitrate; char country[4]; };
#define RADIO_MAX 100
/* blocking: top stations (what empty) or a search; returns the count */
int  radio_fetch(const char *what, struct Station *out, int max, char *err, int errlen);

/* ---- platform bits ------------------------------------------------------ */

/* the folder for prefs, playlist, favourites (ends in a separator) */
const char *aw_pref_dir(void);
/* the folder the program and its skins are in (ends in a separator) */
const char *aw_base_dir(void);

/* Android: the media library (dandroid.c) */
#ifdef __ANDROID__
int aw_android_has_audio_permission(void);
int aw_android_list_audio(void (*add)(const char *uri, const char *name));
SDL_RWops *aw_android_open(const char *uri);
#endif
/* a name for the next file the chooser adds (NULL: from the file name) */
extern const char *aw_choose_name;

#endif
