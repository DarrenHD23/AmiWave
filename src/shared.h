/*
 * AmiWave - state shared between the GUI task and the player process
 */
#ifndef AW_SHARED_H
#define AW_SHARED_H

#include <exec/types.h>
#include <exec/semaphores.h>
#include <exec/tasks.h>
#include "vis.h"
#include "platform.h"

#include "awversion.h"
#define AW_STR       128
#define AW_URL       512
#define VIS_BUF      16384    /* = AUDIO_FRAMES in player.c (the largest buffer) */

/* MP3 decoder choice */
enum {
    DEC_AUTO = 0,               /* the ZZ9000 if aar.library is there, else
                                   PowerPC if WarpOS is, else 68k        */
    DEC_68K,
    DEC_PPC,
    DEC_MHI,                    /* an MHI hardware decoder (mhi_driver)  */
    DEC_ZZ9K,                   /* the ZZ9000's ARM (MP3, FLAC, Ogg)     */
    DEC_DSP,                    /* 68k + the AA3000+'s DSP3210 (MP3)     */
    DEC_MPEGA,                  /* mpega.library (68k assembly, MP1/2/3) */
    NDECODERS
};

/* player state */
enum {
    PS_STOPPED = 0,
    PS_CONNECTING,
    PS_BUFFERING,
    PS_PLAYING,
    PS_PAUSED,
    PS_ERROR
};

/* commands from the GUI */
enum {
    PC_NONE = 0,
    PC_PLAY,
    PC_STOP,
    PC_PAUSE,
    PC_RESUME,
    PC_SEEK,                  /* to cmd_seek / 1000 of a local file     */
    PC_QUIT
};

struct PlayerShared {
    struct SignalSemaphore lock;

    struct Task *gui_task;
    ULONG gui_sigmask;          /* signalled on every status change      */
    struct Task *player_task;   /* valid while the player is running      */

    /* GUI -> player (under lock) */
    int  cmd;
    char cmd_url[AW_URL];
    int  cmd_seek;              /* permille, with PC_SEEK                 */
    volatile int volume;        /* 0..64, read by the player directly     */
    volatile int decoder_pref;  /* DEC_..., used from the next track on   */
    volatile int dsp_imdct;     /* the DSP does the IMDCT as well as the synthesis now */
    volatile int dsp_half;      /* 68k + DSP3210: half the sample rate (read when a track starts) */
    volatile int paula;         /* the sound straight to Paula, not through AHI (read when a track starts) */
    volatile ULONG paula_hz;    /* ... and what it plays at now; 0: it goes through AHI */
    char paula_note[64];        /* why it couldn't */
    volatile int dsp_off;       /* given up on, until the decoder is chosen again: 1 dsp3210mpeg, 2 the 68k + DSP decoder */
    volatile int dsp_want;      /* the player decodes with the DSP or is about to (DSP Fractal keeps off it) */
    char mhi_driver[256];       /* path of the MHI library, under lock    */
    volatile UBYTE mhi_reopen;  /* its ENV: settings were changed: open it again */
    unsigned char mhi_lg[128];  /* MHI: spectrum read from the MP3 data   */
    volatile ULONG mhi_seq;     /* changes when mhi_lg does               */
    volatile int spec_off;      /* the visualiser is off: no MHI spectra needed */
    volatile ULONG mp3_err;     /* MP3 frames the 68k decoder had to skip (this track) */
    volatile ULONG ahi_dry;     /* times AHI played all it had before the next buffer came */
    volatile ULONG ahi_restarts; /* times AHI stopped giving buffers back and was opened afresh */
    volatile ULONG net_kb;      /* a radio stream: KB waiting in AmiWave's buffer */
    volatile ULONG mhi_dry;     /* times the MHI driver had no buffer left (this track) */
    volatile ULONG mhi_back;    /* buffers the MHI driver has given back (this track) */
    volatile UWORD mhi_held;    /* buffers it holds now */
    volatile int mhi_eq;        /* EQ_... preset for the MHI driver       */
    /* the graphic equaliser (68k libmad decoding and 10-band MHI drivers):
       -12..+12 dB per band (60 Hz .. 16 kHz), a preamp of the same range;
       eq_seq changes whenever any of it does */
    volatile signed char eq_band[10];
    volatile signed char eq_pre;
    volatile int eq_on;
    volatile ULONG eq_seq;

    /* player -> GUI (under lock) */
    int   state;
    int   finished;             /* set when a track ran to its end        */
    int   is_stream;
    char  title[AW_STR];
    char  artist[AW_STR];
    char  title_w[AW_STR];  /* the same with Cyrillic kept, for the smooth fonts; "" = as above */
    char  artist_w[AW_STR];
    char  message[AW_STR];
    ULONG samplerate;
    ULONG bitrate;              /* kbit/s                                 */
    ULONG elapsed;              /* seconds played                         */
    ULONG elapsed_ms;           /* the same in ms, as of the last report  */
    ULONG duration;             /* seconds, 0 if unknown (streams)        */
    int   seekable;
    char  decoder[32];          /* "68k", "PPC", "MHI <driver>", "68k+DSP ..." */
    char  mhi_note[64];         /* why the MHI driver isn't playing, or "" */
    char  mhi_times[100];
    UBYTE dec_pct, synth_pct;        /* 68k decoder: share of the time in decoding / synthesis */
    volatile UWORD dec_pm;      /* the PowerPC decoder's share, in tenths of a percent */
    volatile UBYTE mhi_warmup;       /* player: mhimdev is about to start the DSP (~12 s) */
    volatile UBYTE mhi_warmup_shown; /* GUI: the "please wait" window is up */        /* how long the MHI driver took to start */

    /* visualisation: mono copy of the buffer that is audible right now.
       Two halves; vis_idx is the one the GUI may read. */
    WORD  vis[2][VIS_BUF];
    volatile ULONG vis_frames[2];
    volatile int   vis_idx;
    volatile ULONG vis_seq;
    volatile ULONG vis_t0;      /* E-clock (low word) when that block began to play */
};

/* player.c */
BOOL player_start(struct PlayerShared *ps);
void player_command(struct PlayerShared *ps, int cmd, const char *url);
void player_quit(struct PlayerShared *ps);

/* small string helper used everywhere */
void aw_strlcpy(char *dst, const char *src, LONG size);

/* the log window (logwin.c): debug lines and what goes to T:AmiWave.log;
   any task may add lines */
BOOL aw_logwin_is_open(void);
void aw_logwin_put(const char *line);

/* where the player process is, when it is in something that can wait
   (NULL: decoding); and a count it moves on every round of its loops. The
   GUI shows the place when the count stands still while playing. */
extern volatile const char *aw_player_where;
extern volatile ULONG aw_player_beat;
void aw_log_line(const char *what);             /* to T:AmiWave.log and the log window */
extern volatile ULONG aw_net_rx;                /* moves on whenever something came from the network */
extern volatile UBYTE aw_net_want;              /* the player waits for more from the network */
void player_watch_card(struct PlayerShared *ps);  /* a Z3660's stuck interrupt */

/* does this MHI driver decode on the AA3000+'s DSP3210? mhimdev.library (for
   dsp3210mpeg.device) does; the others (mhiz3660 and so on) leave it alone */
static __inline int mhi_drives_dsp(const char *path)
{
    const char *f = path, *p;
    for (p = path; *p; p++) if (*p == '/' || *p == ':') f = p + 1;
    for (; *f; f++) {
        char c[4];
        int i;
        for (i = 0; i < 4; i++) {
            c[i] = f[i];
            if (!c[i]) return 0;
            if (c[i] >= 'A' && c[i] <= 'Z') c[i] += 32;
        }
        if (c[0] == 'm' && c[1] == 'd' && c[2] == 'e' && c[3] == 'v') return 1;
    }
    return 0;
}

#endif
