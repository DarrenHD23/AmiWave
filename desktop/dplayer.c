/*
 * AmiWave desktop: the player thread. libmad decodes (with AmiWave's
 * graphic equaliser inside layer III), SDL plays (a queue of about a third
 * of a second), and the last samples are kept for the visualisers.
 */
#include <stdlib.h>
#include <string.h>
#include <stdio.h>
#include "aw.h"
#include "mad.h"

/* libmad's allocations (libmad/config.h) */
void *aw_mad_malloc(size_t n) { return malloc(n ? n : 1); }
void *aw_mad_calloc(size_t n, size_t s) { return calloc(n ? n : 1, s ? s : 1); }
void  aw_mad_free(void *p) { free(p); }

enum { C_NONE, C_PLAY, C_STOP, C_QUIT };

static SDL_Thread *th;
static SDL_mutex *lk;
static SDL_cond *cv;
static int cmd = C_NONE;
static char cmd_url[1024];
static volatile int abort_flag;     /* a new command: stop waiting */
static volatile int paused, seek_req = -1, volume = 48;
static struct DPlayerState st;

static SDL_AudioDeviceID dev;
static unsigned long dev_rate;

static short visr[VIS_RING];
static unsigned long vis_written;   /* frames into the queue, ever */

/* ---- the equaliser (as src/player.c) ----------------------------------- */
extern mad_fixed_t const *volatile aw_eq_gain;   /* layer3.c */
static mad_fixed_t eq_tab[576 + 32];
static int eq_on, eq_pre, eq_seq, eq_tab_seq = -1;
static unsigned long eq_tab_rate;
static signed char eq_band[10];
static int eq_headroom;
static const long eq_db[43] = {
    16937132,19003775,21322586,23924335,26843546,30118954,33794022,37917516,42544153,47735324,53559915,
    60095213,67427938,75655391,84886745,95244494,106866080,119905714,134536424,150952350,169371322,
    190037749,213225862,239243352,268435456,301189535,337940217,379175160,425441527,477353244,535599149,
    600952130,674279380,756553907,848867446,952444939,1068660799,1199057137,1345364236,1509523501,
    1693713225,1900377495,2132258619
};
static const unsigned short eq_fc[10] = { 60, 170, 310, 600, 1000, 3000, 6000, 12000, 14000, 16000 };

static long ilog2q8(unsigned long x)
{
    int n = 0;
    if (!x) return 0;
    while ((x >> n) > 1) n++;
    return ((long)n << 8) + (long)(n >= 8 ? (x >> (n - 8)) & 255 : (x << (8 - n)) & 255);
}

static mad_fixed_t eq_gain_at(unsigned long f)
{
    long db16, lf = ilog2q8(f), q;
    int k;
    if (f <= eq_fc[0]) db16 = eq_band[0] * 16;
    else if (f >= eq_fc[9]) db16 = eq_band[9] * 16;
    else {
        for (k = 0; k < 9 && f > eq_fc[k + 1]; k++) ;
        {
            long la = ilog2q8(eq_fc[k]), lb = ilog2q8(eq_fc[k + 1]);
            long t = lb > la ? ((lf - la) << 8) / (lb - la) : 0;
            db16 = (eq_band[k] * 16 * (256 - t) + eq_band[k + 1] * 16 * t) >> 8;
        }
    }
    db16 += eq_pre * 16 - eq_headroom * 16;
    if (db16 < -24 * 16) db16 = -24 * 16;
    if (db16 > 18 * 16) db16 = 18 * 16;
    q = db16 + 24 * 16;
    k = (int)(q >> 4);
    if (k >= 42) return eq_db[42];
    return eq_db[k] + (mad_fixed_t)(((eq_db[k + 1] - eq_db[k]) >> 4) * (q & 15));
}

static void eq_refresh(unsigned long rate)
{
    int i, flat = 1;
    SDL_LockMutex(lk);
    if (eq_seq == eq_tab_seq && rate == eq_tab_rate) { SDL_UnlockMutex(lk); return; }
    eq_tab_seq = eq_seq;
    eq_tab_rate = rate;
    if (eq_on) {
        flat = eq_pre == 0;
        for (i = 0; i < 10 && flat; i++) if (eq_band[i]) flat = 0;
    }
    aw_eq_gain = NULL;
    if (!flat) {
        eq_headroom = 0;
        for (i = 0; i < 10; i++) if (eq_band[i] + eq_pre > eq_headroom) eq_headroom = eq_band[i] + eq_pre;
        for (i = 0; i < 576; i++) eq_tab[i] = eq_gain_at((unsigned long)((2 * i + 1) * rate / 2304));
        for (i = 0; i < 32; i++) eq_tab[576 + i] = eq_gain_at((unsigned long)((2 * i + 1) * rate / 128));
        aw_eq_gain = eq_tab;
    }
    SDL_UnlockMutex(lk);
}

/* ---- state -------------------------------------------------------------- */

static void set_state(int state, const char *msg)
{
    SDL_LockMutex(lk);
    st.state = state;
    aw_strlcpy(st.message, msg ? msg : "", sizeof(st.message));
    st.seq++;
    SDL_UnlockMutex(lk);
}

static int pending(void)
{
    int c;
    SDL_LockMutex(lk);
    c = cmd;
    SDL_UnlockMutex(lk);
    return c != C_NONE;
}

static unsigned long dev_buf;       /* frames in the device's own buffer */

static int open_audio(unsigned long rate)
{
    SDL_AudioSpec want, have;
    if (dev && rate == dev_rate) return 1;
    if (dev) { SDL_CloseAudioDevice(dev); dev = 0; }
    memset(&want, 0, sizeof(want));
    want.freq = (int)rate;
    want.format = AUDIO_S16SYS;
    want.channels = 2;
    want.samples = 1024;            /* short: the visualiser stays close to what is heard */
    dev = SDL_OpenAudioDevice(NULL, 0, &want, &have, SDL_AUDIO_ALLOW_SAMPLES_CHANGE);
    if (!dev) return 0;
    dev_buf = have.samples;
    dev_rate = rate;
    SDL_PauseAudioDevice(dev, paused);
    return 1;
}

static unsigned long queued_frames(void)
{
    return dev ? SDL_GetQueuedAudioSize(dev) / 4 : 0;
}

static short clip16(mad_fixed_t s)
{
    s += 1L << (MAD_F_FRACBITS - 16);
    if (s >= MAD_F_ONE) s = MAD_F_ONE - 1;
    else if (s < -MAD_F_ONE) s = -MAD_F_ONE;
    return (short)(s >> (MAD_F_FRACBITS + 1 - 16));
}

/* ---- playing one location ----------------------------------------------- */

#define INBUF 32768

/* 1: played to the end; 0: stopped by a command; -1: failed */
static int play_one(const char *url)
{
    struct DSource src;
    struct mad_stream ms;
    struct mad_frame mf;
    struct mad_synth msy;
    unsigned char *in = malloc(INBUF + MAD_BUFFER_GUARD);
    short *pcm = malloc(1152 * 2 * sizeof(short));
    unsigned long base_ms = 0, frames_base = 0, t_dec = 0, t_win = SDL_GetTicks(), audio_ms = 0;
    int eof = 0, result = 0, started = 0, r;
    long remain = 0;

    if (!in || !pcm) { free(in); free(pcm); set_state(PS_ERROR, "Out of memory"); return -1; }
    if (!aw_strnicmp(url, "http", 4)) set_state(PS_CONNECTING, "Connecting...");
    r = dsrc_open(&src, url, &abort_flag);
    if (r) {
        if (r == -2) { dsrc_close(&src); free(in); free(pcm); return 0; }
        set_state(PS_ERROR, src.error[0] ? src.error : "Can't open it");
        dsrc_close(&src);
        free(in); free(pcm);
        return -1;
    }
    SDL_LockMutex(lk);
    aw_strlcpy(st.title, src.title, sizeof(st.title));
    aw_strlcpy(st.artist, src.artist, sizeof(st.artist));
    st.duration_ms = src.seekable ? src.mi.duration_ms : 0;
    st.seekable = src.seekable;
    st.stream = src.is_net;
    st.elapsed_ms = 0;
    st.bitrate = src.bitrate;
    st.seq++;
    SDL_UnlockMutex(lk);

    mad_stream_init(&ms);
    mad_frame_init(&mf);
    mad_synth_init(&msy);
    if (dev) SDL_ClearQueuedAudio(dev);
    frames_base = vis_written;

    for (;;) {
        unsigned int i, n;
        unsigned long t0;
        if (pending()) { result = 0; break; }
        if (paused) {
            if (dev) SDL_PauseAudioDevice(dev, 1);
            SDL_Delay(20);
            if (src.is_net && dsrc_buffered(&src) > 200 * 1024) { /* a long pause on the radio: it goes on */ }
            continue;
        }
        if (dev) SDL_PauseAudioDevice(dev, 0);
        if (seek_req >= 0) {
            int pm = seek_req;
            seek_req = -1;
            if (src.seekable && dsrc_seek(&src, pm) == 0) {
                mad_frame_finish(&mf); mad_stream_finish(&ms); mad_synth_finish(&msy);
                mad_stream_init(&ms); mad_frame_init(&mf); mad_synth_init(&msy);
                remain = 0;
                eof = 0;
                if (dev) SDL_ClearQueuedAudio(dev);
                base_ms = src.mi.duration_ms * (unsigned long)pm / 1000;
                frames_base = vis_written;
            }
        }
        /* refill */
        if (ms.buffer == NULL || ms.error == MAD_ERROR_BUFLEN) {
            long got;
            if (eof) {
                /* all decoded: let the queue play out */
                while (queued_frames() > 0 && !pending()) SDL_Delay(20);
                result = pending() ? 0 : 1;
                break;
            }
            if (ms.next_frame) {
                remain = (long)(ms.bufend - ms.next_frame);
                memmove(in, ms.next_frame, (size_t)remain);
            } else remain = 0;
            got = dsrc_read(&src, in + remain, INBUF - remain, &abort_flag);
            if (got == -2) { result = 0; break; }
            if (got < 0) {
                if (started) { set_state(PS_ERROR, src.error[0] ? src.error : "The stream broke off"); result = -1; }
                else { set_state(PS_ERROR, src.error[0] ? src.error : "Can't read it"); result = -1; }
                break;
            }
            if (got == 0) { memset(in + remain, 0, MAD_BUFFER_GUARD); got = MAD_BUFFER_GUARD; eof = 1; }
            mad_stream_buffer(&ms, in, (unsigned long)(remain + got));
            ms.error = MAD_ERROR_NONE;
        }
        t0 = SDL_GetTicks();
        eq_refresh(mf.header.samplerate ? mf.header.samplerate : 44100);
        if (mad_frame_decode(&mf, &ms)) {
            if (ms.error == MAD_ERROR_BUFLEN) continue;
            if (MAD_RECOVERABLE(ms.error)) continue;
            set_state(PS_ERROR, "MP3 decoding error");
            result = -1;
            break;
        }
        mad_synth_frame(&msy, &mf);
        t_dec += SDL_GetTicks() - t0;
        if (!open_audio(mf.header.samplerate)) { set_state(PS_ERROR, "No sound output"); result = -1; break; }
        if (!started) {
            started = 1;
            SDL_LockMutex(lk);
            st.state = PS_PLAYING;
            st.message[0] = 0;
            st.rate = mf.header.samplerate;
            if (!st.bitrate || !src.is_net) st.bitrate = mf.header.bitrate / 1000;
            st.seq++;
            SDL_UnlockMutex(lk);
        }
        n = msy.pcm.length;
        {
            const mad_fixed_t *l = msy.pcm.samples[0];
            const mad_fixed_t *rr = msy.pcm.channels == 2 ? msy.pcm.samples[1] : msy.pcm.samples[0];
            int vol = volume;
            SDL_LockMutex(lk);
            for (i = 0; i < n; i++) {
                short a = clip16(l[i]), b = clip16(rr[i]);
                visr[(vis_written + i) % VIS_RING] = (short)(((int)a + b) / 2);
                pcm[i * 2] = (short)(a * vol / 64);
                pcm[i * 2 + 1] = (short)(b * vol / 64);
            }
            vis_written += n;
            SDL_UnlockMutex(lk);
        }
        SDL_QueueAudio(dev, pcm, n * 4);
        {   /* AW_DUMP=file: a copy of what is played, for testing */
            static FILE *dump;
            static int tried;
            if (!tried) { const char *d = getenv("AW_DUMP"); tried = 1; if (d) dump = fopen(d, "wb"); }
            if (dump) { fwrite(pcm, 4, (size_t)n, dump); fflush(dump); }
        }
        audio_ms += n * 1000 / (mf.header.samplerate ? mf.header.samplerate : 44100);
        /* stay about a third of a second ahead */
        while (queued_frames() > dev_rate / 3 && !pending() && !paused && seek_req < 0) SDL_Delay(10);
        SDL_LockMutex(lk);
        {
            unsigned long played = vis_written - frames_base - queued_frames();
            st.elapsed_ms = base_ms + (unsigned long)((unsigned long long)played * 1000 / (dev_rate ? dev_rate : 44100));
        }
        if (src.is_net) {
            SDL_LockMutex(src.lock);
            if (src.info_changed) {
                aw_strlcpy(st.title, src.title, sizeof(st.title));
                aw_strlcpy(st.artist, src.artist, sizeof(st.artist));
                src.info_changed = 0;
                st.seq++;
            }
            st.net_kb = src.rcount / 1024;
            SDL_UnlockMutex(src.lock);
        }
        if (SDL_GetTicks() - t_win >= 1000) {
            unsigned long span = SDL_GetTicks() - t_win;
            st.dec_pct = (int)(t_dec * 100 / (span ? span : 1));
            t_dec = 0;
            t_win = SDL_GetTicks();
        }
        SDL_UnlockMutex(lk);
    }
    mad_synth_finish(&msy);
    mad_frame_finish(&mf);
    mad_stream_finish(&ms);
    dsrc_close(&src);
    free(in);
    free(pcm);
    (void)audio_ms;
    return result;
}

static int thread_main(void *ud)
{
    (void)ud;
    for (;;) {
        int c, r;
        char url[1024];
        SDL_LockMutex(lk);
        while (cmd == C_NONE) SDL_CondWait(cv, lk);
        c = cmd;
        cmd = C_NONE;
        abort_flag = 0;
        aw_strlcpy(url, cmd_url, sizeof(url));
        SDL_UnlockMutex(lk);
        if (c == C_QUIT) break;
        if (c == C_STOP) {
            if (dev) SDL_ClearQueuedAudio(dev);
            set_state(PS_STOPPED, NULL);
            continue;
        }
        r = play_one(url);
        if (dev && pending()) SDL_ClearQueuedAudio(dev);
        SDL_LockMutex(lk);
        if (r == 1) { st.state = PS_STOPPED; st.finished = 1; st.seq++; }
        else if (r == 0 && cmd == C_NONE) { st.state = PS_STOPPED; st.seq++; }
        SDL_UnlockMutex(lk);
    }
    if (dev) SDL_CloseAudioDevice(dev);
    dev = 0;
    return 0;
}

/* ---- the GUI's side ----------------------------------------------------- */

void player_init(void)
{
    lk = SDL_CreateMutex();
    cv = SDL_CreateCond();
    th = SDL_CreateThread(thread_main, "AmiWave Player", NULL);
}

static void send(int c, const char *url)
{
    SDL_LockMutex(lk);
    cmd = c;
    if (url) aw_strlcpy(cmd_url, url, sizeof(cmd_url));
    abort_flag = 1;
    st.finished = 0;
    SDL_CondSignal(cv);
    SDL_UnlockMutex(lk);
}

void player_quit(void)
{
    if (!th) return;
    send(C_QUIT, NULL);
    SDL_WaitThread(th, NULL);
    th = NULL;
}

void player_play(const char *location) { paused = 0; seek_req = -1; send(C_PLAY, location); }
void player_stop(void) { paused = 0; send(C_STOP, NULL); }
void player_pause(int on)
{
    paused = on;
    SDL_LockMutex(lk);
    if (st.state == PS_PLAYING && on) st.state = PS_PAUSED;
    else if (st.state == PS_PAUSED && !on) st.state = PS_PLAYING;
    st.seq++;
    SDL_UnlockMutex(lk);
}
void player_seek(int permille) { seek_req = permille < 0 ? 0 : permille > 1000 ? 1000 : permille; }
void player_volume(int v) { volume = v < 0 ? 0 : v > 64 ? 64 : v; }

void player_eq(int on, const signed char *bands, int pre)
{
    SDL_LockMutex(lk);
    eq_on = on;
    memcpy(eq_band, bands, 10);
    eq_pre = pre;
    eq_seq++;
    SDL_UnlockMutex(lk);
}

void player_get(struct DPlayerState *out)
{
    SDL_LockMutex(lk);
    *out = st;
    SDL_UnlockMutex(lk);
}

int player_vis(short *out)
{
    unsigned long end, q;
    int i;
    SDL_LockMutex(lk);
    /* what is being heard now: behind what was decoded by what is still
       queued and by the device's own buffer */
    q = queued_frames() + dev_buf;
    end = vis_written > q ? vis_written - q : 0;
    if (st.state != PS_PLAYING || end < 256) {
        SDL_UnlockMutex(lk);
        memset(out, 0, 256 * sizeof(short));
        return 0;
    }
    for (i = 0; i < 256; i++) out[i] = visr[(end - 256 + i) % VIS_RING];
    SDL_UnlockMutex(lk);
    return 1;
}
