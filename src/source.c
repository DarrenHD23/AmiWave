/*
 * AmiWave - input sources
 *
 *  - local MP3 files (reads ID3v2 / ID3v1 for title and artist)
 *  - http:// streams: Shoutcast / Icecast with ICY metadata, redirects,
 *    and .pls / .m3u playlist URLs
 *
 * The network code uses bsdsocket.library (Roadshow, AmiTCP, Miami...).
 * It is opened by the process that plays, because sockets belong to the
 * task that opened the library.
 */
#include <exec/types.h>
#include <exec/memory.h>
#include <dos/dos.h>
#include <proto/exec.h>
#include <proto/dos.h>

#if __has_include(<proto/bsdsocket.h>)
#include <proto/bsdsocket.h>
#else
#include <proto/socket.h>
#endif
#include <sys/socket.h>
#if __has_include(<sys/filio.h>)
#include <sys/filio.h>
#endif
#if __has_include(<sys/ioctl.h>)
#include <sys/ioctl.h>
#endif
#include <netinet/in.h>
#include <netdb.h>

#include <string.h>

#include "source.h"
#include "tls.h"
#include "translit.h"
#include "fontdata.h"

#ifdef __amigaos4__
/* AmigaOS 4 replaced Seek() with 64-bit calls */
static LONG aw_seek(BPTR fh, LONG pos, LONG mode)
{
    int64 old = GetFilePosition(fh);
    if (!ChangeFilePosition(fh, pos, mode)) return -1;
    return (LONG)old;
}
#define Seek aw_seek
#endif
#include "shared.h"

int src_other_codecs;                /* FLAC / Ogg streams welcome (ZZ9000) */

struct Library *SocketBase = NULL;   /* opened on demand, see net_init() */
#ifdef __amigaos4__
struct SocketIFace *ISocket = NULL;
#endif

#define RING_SIZE      (192 * 1024)
#define AW_EWOULDBLOCK 35
#define AW_EINPROGRESS 36
#define AW_EINTR       4

#define CONNECT_TIMEOUT 12
#define READ_TIMEOUT    12      /* seconds without data: the stream has stalled */

/* ------------------------------------------------------------------ */
/* small helpers                                                        */
/* ------------------------------------------------------------------ */

static int lower(int c)
{
    if (c >= 'A' && c <= 'Z') return c + 32;
    return c;
}

static int strnicmp_aw(const char *a, const char *b, int n)
{
    while (n-- > 0) {
        int ca = lower((unsigned char)*a++), cb = lower((unsigned char)*b++);
        if (ca != cb) return ca - cb;
        if (!ca) return 0;
    }
    return 0;
}

static const char *stristr_aw(const char *h, const char *n)
{
    int ln = strlen(n);
    for (; *h; h++)
        if (strnicmp_aw(h, n, ln) == 0) return h;
    return NULL;
}

static int ends_with_i(const char *s, const char *ext)
{
    int ls = strlen(s), le = strlen(ext);
    /* ignore a query string */
    const char *q = strchr(s, '?');
    if (q) ls = q - s;
    return ls >= le && strnicmp_aw(s + ls - le, ext, le) == 0;
}

static LONG atol_aw(const char *s)
{
    LONG v = 0;
    while (*s == ' ') s++;
    while (*s >= '0' && *s <= '9') v = v * 10 + (*s++ - '0');
    return v;
}

static void trim(char *s)
{
    int l = strlen(s);
    while (l > 0 && (s[l - 1] == ' ' || s[l - 1] == '\r' || s[l - 1] == '\n' || s[l - 1] == '\t'))
        s[--l] = 0;
    while (*s == ' ' || *s == '\t') memmove(s, s + 1, strlen(s));
}

const char *src_display_name(const char *loc)
{
    const char *p = loc, *last = loc;
    if (strnicmp_aw(loc, "http://", 7) == 0 || strnicmp_aw(loc, "https://", 8) == 0)
        return loc;
    for (; *p; p++)
        if (*p == '/' || *p == ':') last = p + 1;
    return last;
}

/* ------------------------------------------------------------------ */
/* text decoding for tags and metadata (to Latin-1, the Amiga charset)  */
/* ------------------------------------------------------------------ */

/* a character past Latin-1: Cyrillic, Greek or accented Latin spelled in
   Latin letters, else '?' */
static int src_wide;        /* 1: Cyrillic kept as AW_WIDE pairs (fontdata.h) */

static LONG put_wide(char *dst, LONG o, LONG dsize, ULONG cp)
{
    char t[5];
    int k, j;
    if (src_wide && ((cp >= 0x400 && cp < 0x460) || cp == 0x490 || cp == 0x491)) {
        if (o < dsize - 2) {
            dst[o++] = (char)AW_WIDE;
            dst[o++] = (char)(AW_WIDE_BASE + (cp >= 0x490 ? 96 + (cp - 0x490) : cp - 0x400));
        }
        return o;
    }
    k = aw_translit(cp, t);
    if (k < 0) return o;
    if (k == 0) { t[0] = '?'; k = 1; }
    for (j = 0; j < k && o < dsize - 1; j++) dst[o++] = t[j];
    return o;
}

static void utf8_to_latin1(char *dst, const UBYTE *src, LONG len, LONG dsize)
{
    LONG i = 0, o = 0;
    while (i < len && o < dsize - 1) {
        UBYTE c = src[i];
        if (c == 0) break;
        if (c < 0x80) { dst[o++] = c; i++; }
        else if ((c & 0xE0) == 0xC0 && i + 1 < len) {
            ULONG cp = ((c & 0x1F) << 6) | (src[i + 1] & 0x3F);
            if (cp < 256) dst[o++] = (char)cp;
            else o = put_wide(dst, o, dsize, cp);
            i += 2;
        } else if ((c & 0xF0) == 0xE0) {
            ULONG cp = 0;
            if (i + 2 < len) cp = ((c & 0x0F) << 12) | ((src[i + 1] & 0x3F) << 6) | (src[i + 2] & 0x3F);
            /* a few common typographic characters */
            if (cp == 0x2019 || cp == 0x2018) dst[o++] = '\'';
            else if (cp == 0x201C || cp == 0x201D) dst[o++] = '"';
            else if (cp == 0x2013 || cp == 0x2014) dst[o++] = '-';
            else o = put_wide(dst, o, dsize, cp);
            i += 3;
        } else if ((c & 0xF8) == 0xF0) { dst[o++] = '?'; i += 4; }
        else { dst[o++] = c; i++; }   /* not UTF-8 after all: keep Latin-1 */
    }
    dst[o] = 0;
}

static int looks_utf8(const UBYTE *s, LONG len)
{
    LONG i;
    int multi = 0;
    for (i = 0; i < len && s[i]; i++) {
        if (s[i] < 0x80) continue;
        if ((s[i] & 0xE0) == 0xC0 && i + 1 < len && (s[i + 1] & 0xC0) == 0x80) { multi = 1; i++; continue; }
        if ((s[i] & 0xF0) == 0xE0 && i + 2 < len && (s[i + 1] & 0xC0) == 0x80 && (s[i + 2] & 0xC0) == 0x80) { multi = 1; i += 2; continue; }
        return 0;
    }
    return multi;
}

static void id3_text(char *dst, LONG dsize, const UBYTE *p, LONG len)
{
    UBYTE enc;
    LONG o = 0, i;
    dst[0] = 0;
    if (len < 1) return;
    enc = p[0];
    p++; len--;
    if (enc == 1 || enc == 2) {          /* UTF-16 (with BOM) / UTF-16BE */
        int be = 1;
        if (enc == 1 && len >= 2) {
            if (p[0] == 0xFF && p[1] == 0xFE) be = 0;
            if ((p[0] == 0xFF && p[1] == 0xFE) || (p[0] == 0xFE && p[1] == 0xFF)) { p += 2; len -= 2; }
        }
        for (i = 0; i + 1 < len && o < dsize - 1; i += 2) {
            UWORD cp = be ? (p[i] << 8) | p[i + 1] : (p[i + 1] << 8) | p[i];
            if (cp == 0) break;
            if (cp < 256) dst[o++] = (char)cp;
            else o = put_wide(dst, o, dsize, cp);
        }
        dst[o] = 0;
    } else if (enc == 3) {
        utf8_to_latin1(dst, p, len, dsize);
    } else {
        for (i = 0; i < len && p[i] && o < dsize - 1; i++) dst[o++] = p[i];
        dst[o] = 0;
    }
    trim(dst);
}

static ULONG be32(const UBYTE *p) { return ((ULONG)p[0] << 24) | ((ULONG)p[1] << 16) | ((ULONG)p[2] << 8) | p[3]; }
static ULONG syncsafe(const UBYTE *p) { return ((ULONG)(p[0] & 0x7f) << 21) | ((ULONG)(p[1] & 0x7f) << 14) | ((ULONG)(p[2] & 0x7f) << 7) | (p[3] & 0x7f); }

static void parse_id3v2(struct Source *s, const UBYTE *tag, LONG size, int ver)
{
    LONG pos = 0;
    while (pos + 10 <= size) {
        const UBYTE *f = tag + pos;
        LONG fsize, hdr;
        char id[5];
        if (ver == 2) {
            if (pos + 6 > size || f[0] == 0) break;
            id[0] = f[0]; id[1] = f[1]; id[2] = f[2]; id[3] = 0;
            fsize = (f[3] << 16) | (f[4] << 8) | f[5];
            hdr = 6;
        } else {
            if (f[0] == 0) break;
            CopyMem((APTR)f, id, 4); id[4] = 0;
            fsize = (ver == 4) ? (LONG)syncsafe(f + 4) : (LONG)be32(f + 4);
            hdr = 10;
        }
        if (fsize <= 0 || pos + hdr + fsize > size) break;
        if (!strcmp(id, "TIT2") || !strcmp(id, "TT2")) {
            id3_text(s->title, sizeof(s->title), f + hdr, fsize);
            src_wide = 1;
            id3_text(s->title_w, sizeof(s->title_w), f + hdr, fsize);
            src_wide = 0;
        } else if (!strcmp(id, "TPE1") || !strcmp(id, "TP1")) {
            id3_text(s->artist, sizeof(s->artist), f + hdr, fsize);
            src_wide = 1;
            id3_text(s->artist_w, sizeof(s->artist_w), f + hdr, fsize);
            src_wide = 0;
        }
        pos += hdr + fsize;
    }
}

static void read_tags(struct Source *s)
{
    UBYTE h[10];
    LONG start = 0;

    if (Read(s->fh, h, 10) == 10 && h[0] == 'I' && h[1] == 'D' && h[2] == '3') {
        LONG size = syncsafe(h + 6);
        int ver = h[3];
        start = 10 + size + ((h[5] & 0x10) ? 10 : 0);
        if (size > 0 && size < 512 * 1024 && !(h[5] & 0x80)) {   /* no unsync support */
            UBYTE *tag = AllocVec(size, MEMF_ANY);
            if (tag) {
                if (Read(s->fh, tag, size) == size) {
                    LONG skip = 0;
                    if ((h[5] & 0x40) && ver >= 3 && size > 4)   /* extended header */
                        skip = (ver == 4) ? (LONG)syncsafe(tag) : (LONG)be32(tag) + 4;
                    if (skip < size) parse_id3v2(s, tag + skip, size - skip, ver);
                }
                FreeVec(tag);
            }
        }
    }

    if (!s->title[0]) {                         /* ID3v1 at the end */
        UBYTE v1[128];
        if (Seek(s->fh, -128, OFFSET_END) >= 0 && Read(s->fh, v1, 128) == 128 &&
            v1[0] == 'T' && v1[1] == 'A' && v1[2] == 'G') {
            CopyMem(v1 + 3, s->title, 30);  s->title[30] = 0;  trim(s->title);
            CopyMem(v1 + 33, s->artist, 30); s->artist[30] = 0; trim(s->artist);
        }
    }
    /* length and seek table */
    {
        LONG end = Seek(s->fh, 0, OFFSET_END);
        end = Seek(s->fh, 0, OFFSET_BEGINNING);    /* returns the old position: the size */
        if (end > start) {
            UBYTE v1[3];
            s->audio_start = start;
            s->audio_end = end;
            if (Seek(s->fh, end - 128, OFFSET_BEGINNING) >= 0 && Read(s->fh, v1, 3) == 3 &&
                v1[0] == 'T' && v1[1] == 'A' && v1[2] == 'G')
                s->audio_end = end - 128;
            if (Seek(s->fh, start, OFFSET_BEGINNING) >= 0) {
                UBYTE *b = AllocVec(8192, MEMF_ANY);
                if (b) {
                    LONG n = Read(s->fh, b, 8192);
                    if (n > 0 && mp3_info(&s->mi, b, n, s->audio_end - s->audio_start) && s->mi.duration_ms)
                        s->seekable = 1;
                    FreeVec(b);
                }
            }
        }
    }
    Seek(s->fh, start, OFFSET_BEGINNING);
}

/* ---- files: reads that run while the player does something else ---- */

#define ABUF_SIZE 32768L

/* waits for a read under way and forgets what was read ahead */
static void async_cancel(struct Source *s)
{
    if (s->apending) {
        while (!GetMsg(s->aport)) WaitPort(s->aport);
        s->apending = 0;
    }
    s->alen = s->apos = 0;
}

static void async_free(struct Source *s)
{
    async_cancel(s);
#if defined(__mc68000__)
    if (s->apkt) FreeDosObject(DOS_STDPKT, s->apkt);
#endif
    if (s->aport) DeleteMsgPort(s->aport);
    if (s->abuf) FreeVec(s->abuf);
    s->apkt = NULL;
    s->aport = NULL;
    s->abuf = NULL;
}

static LONG file_read(struct Source *s, UBYTE *buf, LONG len)
{
    LONG n = Read(s->fh, buf, len);
    if (n < 0) {
        aw_strlcpy(s->error, "Read error", sizeof(s->error));
        return SRC_ERR;
    }
    return n;
}

#if defined(__mc68000__)
static void async_start(struct Source *s)
{
    struct FileHandle *fh = (struct FileHandle *)BADDR(s->fh);
    s->apkt->dp_Type = ACTION_READ;
    s->apkt->dp_Arg1 = fh->fh_Arg1;
    s->apkt->dp_Arg2 = (LONG)s->abuf;
    s->apkt->dp_Arg3 = ABUF_SIZE;
    SendPkt(s->apkt, fh->fh_Type, s->aport);
    s->apending = 1;
}

static LONG file_poll(struct Source *s, UBYTE *buf, LONG len, ULONG sigmask, int wait)
{
    LONG n;
    if (!s->abuf && !s->async_off) {
        s->abuf = AllocVec(ABUF_SIZE, MEMF_PUBLIC);
        s->aport = CreateMsgPort();
        s->apkt = AllocDosObject(DOS_STDPKT, NULL);
        if (!s->abuf || !s->aport || !s->apkt || !((struct FileHandle *)BADDR(s->fh))->fh_Type) {
            async_free(s);
            s->async_off = 1;
        }
    }
    if (s->async_off) return file_read(s, buf, len);

    if (s->apos >= s->alen) {
        if (!s->apending) async_start(s);
        while (!GetMsg(s->aport)) {
            ULONG got;
            if (!wait) return SRC_WAIT;
            got = Wait((1UL << s->aport->mp_SigBit) | sigmask);
            if (got & sigmask) {
                SetSignal(got & sigmask, got & sigmask);    /* the caller looks at it */
                return SRC_INTR;
            }
        }
        s->apending = 0;
        s->apos = 0;
        s->alen = s->apkt->dp_Res1;
        if (s->alen < 0) {
            s->alen = 0;
            aw_strlcpy(s->error, "Read error", sizeof(s->error));
            return SRC_ERR;
        }
        if (s->alen == 0) return SRC_EOF;
    }
    n = s->alen - s->apos;
    if (n > len) n = len;
    CopyMem(s->abuf + s->apos, buf, n);
    s->apos += n;
    if (s->apos >= s->alen) async_start(s);         /* read on meanwhile */
    return n;
}
#else
static LONG file_poll(struct Source *s, UBYTE *buf, LONG len, ULONG sigmask, int wait)
{
    (void)sigmask; (void)wait;
    return file_read(s, buf, len);
}
#endif

int src_seek_to(struct Source *s, LONG off)
{
    if (s->is_net) return SRC_ERR;
    async_cancel(s);
    return Seek(s->fh, off, OFFSET_BEGINNING) < 0 ? SRC_ERR : 0;
}

int src_seek(struct Source *s, int permille)
{
    LONG off;
    if (s->is_net || !s->seekable) return SRC_ERR;
    off = s->audio_start + (LONG)mp3_seek_offset(&s->mi, permille);
    if (off >= s->audio_end) off = s->audio_end - 1;
    return src_seek_to(s, off);
}

/* ------------------------------------------------------------------ */
/* network                                                              */
/* ------------------------------------------------------------------ */

static int net_init(struct Source *s)
{
    if (SocketBase) return 1;
    SocketBase = OpenLibrary("bsdsocket.library", 4);
    if (!SocketBase) {
        aw_strlcpy(s->error, "No TCP/IP stack (bsdsocket.library)", sizeof(s->error));
        return 0;
    }
#ifdef __amigaos4__
    ISocket = (struct SocketIFace *)GetInterface(SocketBase, "main", 1, NULL);
    if (!ISocket) {
        CloseLibrary(SocketBase);
        SocketBase = NULL;
        aw_strlcpy(s->error, "bsdsocket.library has no interface", sizeof(s->error));
        return 0;
    }
#endif
    return 1;
}

void src_net_cleanup(void)
{
    tls_cleanup();          /* AmiSSL first: it uses our SocketBase */
    if (SocketBase) {
#ifdef __amigaos4__
        if (ISocket) DropInterface((struct Interface *)ISocket);
        ISocket = NULL;
#endif
        CloseLibrary(SocketBase);
        SocketBase = NULL;
    }
}

/* for player_watch_card (a Z3660's network can stop until it is nudged) */
volatile ULONG aw_net_rx;
volatile UBYTE aw_net_want;

/* wait until the socket is readable (or writable). 1 ready, 0 timeout,
   SRC_INTR if one of sigmask arrived, SRC_ERR on error */
static int sock_wait(LONG sock, int for_write, LONG seconds, ULONG sigmask)
{
    fd_set fds;
#if defined(__MORPHOS__) || defined(__AROS__)
    struct timeval tv;      /* MorphOS's WaitSelect takes a real struct timeval (64-bit seconds) */
#else
    ULONG tv[2];            /* seconds, microseconds */
#endif
    ULONG sigs = sigmask;
    LONG r;
    aw_net_want = 1;

    FD_ZERO(&fds);
    FD_SET(sock, &fds);
#if defined(__MORPHOS__) || defined(__AROS__)
    tv.tv_sec = seconds;
    tv.tv_usec = 0;
    r = WaitSelect(sock + 1, for_write ? NULL : &fds, for_write ? &fds : NULL, NULL, &tv, &sigs);
#else
    tv[0] = seconds;
    tv[1] = 0;
    r = WaitSelect(sock + 1, for_write ? NULL : (APTR)&fds, for_write ? (APTR)&fds : NULL,
                   NULL, (APTR)tv, &sigs);
#endif
    aw_net_want = 0;
    if (r > 0) aw_net_rx++;
    if (r < 0) return (Errno() == AW_EINTR) ? SRC_INTR : SRC_ERR;
    if (sigs & sigmask) {
        /* WaitSelect took the signal away; put it back for the caller */
        SetSignal(sigs & sigmask, sigs & sigmask);
        return SRC_INTR;
    }
    return r > 0 ? 1 : 0;
}

struct Url {
    char host[128];
    char path[384];
    UWORD port;
    int tls;                /* https:// */
};

/* ---- a connection: plain socket, or TLS over it ---- */

/* >0 bytes, 0 closed, -1 nothing yet (try after waiting), -2 error */
/* for tls.c on MorphOS: OpenSSL's headers there would turn recv/send
   into libc calls, so it reaches the player's socket through these.
   >=0 bytes, -1 try again, -2 error */
LONG aw_sock_recv(LONG sock, void *buf, LONG len)
{
    LONG n = recv(sock, buf, len, 0);
    if (n >= 0) return n;
    n = Errno();
    return (n == AW_EWOULDBLOCK || n == AW_EINTR) ? -1 : -2;
}

LONG aw_sock_send(LONG sock, const void *buf, LONG len)
{
    LONG n = send(sock, (APTR)buf, len, 0);
    if (n >= 0) return n;
    n = Errno();
    return (n == AW_EWOULDBLOCK || n == AW_EINTR) ? -1 : -2;
}

static LONG c_recv(LONG sock, APTR ssl, void *buf, LONG len)
{
    LONG n;
    if (ssl) return tls_read(ssl, buf, len);
    n = recv(sock, buf, len, 0);
    if (n >= 0) return n;
    return Errno() == AW_EWOULDBLOCK ? -1 : -2;
}

/* like sock_wait for reading, but TLS may already hold decrypted data */
static int c_wait(LONG sock, APTR ssl, LONG seconds, ULONG sigmask)
{
    if (ssl && tls_pending(ssl) > 0) return 1;
    return sock_wait(sock, 0, seconds, sigmask);
}

static void c_close(LONG sock, APTR ssl)
{
    if (ssl) tls_free(ssl);
    CloseSocket(sock);
}

/* TLS handshake over a connected socket. The ssl, or NULL (error set;
   *intr when a command interrupted it). */
void (*src_progress)(const char *what);

/* The handshake is a lot of arithmetic for a 68k: run it below the GUI's
   priority so the window keeps answering meanwhile. */
static APTR tls_start(struct Source *s, LONG sock, const char *host, ULONG sigmask, int *intr)
{
    APTR ssl;
    int t;
    struct Task *me = FindTask(NULL);
    BYTE pri = SetTaskPri(me, -1);
    *intr = 0;
    if (src_progress) src_progress("Starting AmiSSL...");
    if (!tls_init(s->error, sizeof(s->error))) { SetTaskPri(me, pri); return NULL; }
    if (src_progress) src_progress("Secure connection...");
    ssl = tls_new(sock, host);
    if (!ssl) { SetTaskPri(me, pri); aw_strlcpy(s->error, "AmiSSL couldn't make a connection", sizeof(s->error)); return NULL; }
    for (t = 0; t < 200; t++) {
        int r = tls_handshake(ssl), w;
        if (r == 1) { SetTaskPri(me, pri); return ssl; }
        if (r < 0) break;
        w = sock_wait(sock, r == 2, CONNECT_TIMEOUT, sigmask);
        if (w == SRC_INTR) { *intr = 1; tls_free(ssl); SetTaskPri(me, pri); return NULL; }
        if (w != 1) break;
    }
    SetTaskPri(me, pri);
    tls_free(ssl);
    aw_strlcpy(s->error, "Secure connection failed (https)", sizeof(s->error));
    return NULL;
}

static int parse_url(const char *u, struct Url *url, char *err)
{
    const char *p, *slash, *colon;
    int hl;

    url->tls = 0;
    if (strnicmp_aw(u, "https://", 8) == 0) { url->tls = 1; p = u + 8; }
    else if (strnicmp_aw(u, "http://", 7) == 0) p = u + 7;
    else {
        aw_strlcpy(err, "Not an http:// address", 128);
        return 0;
    }
    slash = strchr(p, '/');
    if (!slash) slash = p + strlen(p);
    colon = memchr(p, ':', slash - p);
    url->port = url->tls ? 443 : 80;
    hl = (colon ? colon : slash) - p;
    if (hl <= 0 || hl >= (int)sizeof(url->host)) {
        aw_strlcpy(err, "Bad address", 128);
        return 0;
    }
    CopyMem((APTR)p, url->host, hl);
    url->host[hl] = 0;
    if (colon) url->port = (UWORD)atol_aw(colon + 1);
    if (*slash) aw_strlcpy(url->path, slash, sizeof(url->path));
    else aw_strlcpy(url->path, "/", sizeof(url->path));
    return 1;
}

static LONG tcp_connect(struct Source *s, struct Url *url, ULONG sigmask)
{
    struct hostent *he;
    struct sockaddr_in sa;
    LONG sock, one = 1, r;

    aw_player_where = "looking up the server's address";
    aw_net_want = 1;
    he = gethostbyname((STRPTR)url->host);
    aw_player_where = NULL;
    aw_net_want = 0;
    if (he) aw_net_rx++;
    if (!he || !he->h_addr_list || !he->h_addr_list[0]) {
        aw_strlcpy(s->error, "Can't find server ", sizeof(s->error));
        strncat(s->error, url->host, sizeof(s->error) - strlen(s->error) - 1);
        return SRC_ERR;
    }
    sock = socket(AF_INET, SOCK_STREAM, 0);
    if (sock < 0) {
        aw_strlcpy(s->error, "Can't create socket", sizeof(s->error));
        return SRC_ERR;
    }
    IoctlSocket(sock, FIONBIO, (APTR)&one);
    {
        /* a larger receive window: the server can send ahead while the
           player is busy decoding, instead of waiting for the next read */
        LONG rcv = (LONG)src_rcvbuf_kb * 1024;
        setsockopt(sock, SOL_SOCKET, SO_RCVBUF, (APTR)&rcv, sizeof(rcv));
    }

    memset(&sa, 0, sizeof(sa));
    sa.sin_len = sizeof(sa);
    sa.sin_family = AF_INET;
    sa.sin_port = htons(url->port);
    CopyMem(he->h_addr_list[0], &sa.sin_addr, 4);

    r = connect(sock, (struct sockaddr *)&sa, sizeof(sa));
    if (r < 0) {
        LONG e = Errno();
        if (e != AW_EINPROGRESS && e != AW_EWOULDBLOCK) {
            CloseSocket(sock);
            aw_strlcpy(s->error, "Connection refused", sizeof(s->error));
            return SRC_ERR;
        }
        r = sock_wait(sock, 1, CONNECT_TIMEOUT, sigmask);
        if (r != 1) {
            CloseSocket(sock);
            if (r == SRC_INTR) return SRC_INTR;
            aw_strlcpy(s->error, "Connection timed out", sizeof(s->error));
            return SRC_ERR;
        } else {
            LONG soerr = 0;
            LONG len = sizeof(soerr);
            getsockopt(sock, SOL_SOCKET, SO_ERROR, &soerr, (APTR)&len);
            if (soerr) {
                CloseSocket(sock);
                aw_strlcpy(s->error, "Can't connect to server", sizeof(s->error));
                return SRC_ERR;
            }
        }
    }
    return sock;
}

static int send_all(LONG sock, APTR ssl, const char *buf, LONG len, ULONG sigmask)
{
    while (len > 0) {
        LONG n;
        if (ssl) {
            n = tls_write(ssl, buf, len);
            if (n == -1) {
                int w = sock_wait(sock, 1, CONNECT_TIMEOUT, sigmask);
                if (w != 1) return w == SRC_INTR ? SRC_INTR : SRC_ERR;
                continue;
            }
            if (n < 0) return SRC_ERR;
            buf += n;
            len -= n;
            continue;
        }
        n = send(sock, (APTR)buf, len, 0);
        if (n < 0) {
            if (Errno() == AW_EWOULDBLOCK) {
                int w = sock_wait(sock, 1, CONNECT_TIMEOUT, sigmask);
                if (w != 1) return w == SRC_INTR ? SRC_INTR : SRC_ERR;
                continue;
            }
            return SRC_ERR;
        }
        buf += n;
        len -= n;
    }
    return 1;
}

/* ---- ring buffer -------------------------------------------------- */

static void ring_put(struct Source *s, const UBYTE *d, LONG n)
{
    while (n > 0 && s->rcount < s->rsize) {
        LONG chunk = s->rsize - s->rtail;
        if (chunk > n) chunk = n;
        if (chunk > s->rsize - s->rcount) chunk = s->rsize - s->rcount;
        CopyMem((APTR)d, s->ring + s->rtail, chunk);
        s->rtail = (s->rtail + chunk) % s->rsize;
        s->rcount += chunk;
        d += chunk;
        n -= chunk;
    }
}

static LONG ring_get(struct Source *s, UBYTE *d, LONG n)
{
    LONG got = 0;
    while (n > 0 && s->rcount > 0) {
        LONG chunk = s->rsize - s->rhead;
        if (chunk > n) chunk = n;
        if (chunk > s->rcount) chunk = s->rcount;
        CopyMem(s->ring + s->rhead, d, chunk);
        s->rhead = (s->rhead + chunk) % s->rsize;
        s->rcount -= chunk;
        d += chunk;
        n -= chunk;
        got += chunk;
    }
    return got;
}

/* ---- ICY metadata ------------------------------------------------- */

static void parse_meta(struct Source *s)
{
    const char *p = strstr(s->metabuf, "StreamTitle='");
    char text[256], textw[256], *dash;
    const char *end;
    if (!p) return;
    p += 13;
    end = strstr(p, "';");
    if (!end) end = p + strlen(p);
    if (end - p > 250) end = p + 250;
    if (looks_utf8((const UBYTE *)p, end - p)) {
        utf8_to_latin1(text, (const UBYTE *)p, end - p, sizeof(text));
        /* and with Cyrillic kept, for the main window's own fonts */
        src_wide = 1;
        utf8_to_latin1(textw, (const UBYTE *)p, end - p, sizeof(textw));
        src_wide = 0;
    } else {
        CopyMem((APTR)p, text, end - p);
        text[end - p] = 0;
        strcpy(textw, text);
    }
    trim(text);
    trim(textw);
    if (!text[0]) return;
    dash = strstr(textw, " - ");
    if (dash) {
        *dash = 0;
        aw_strlcpy(s->artist_w, textw, sizeof(s->artist_w));
        aw_strlcpy(s->title_w, dash + 3, sizeof(s->title_w));
        trim(s->artist_w);
        trim(s->title_w);
    } else {
        aw_strlcpy(s->title_w, textw, sizeof(s->title_w));
        aw_strlcpy(s->artist_w, s->station, sizeof(s->artist_w));
    }

    dash = strstr(text, " - ");
    if (dash) {
        *dash = 0;
        aw_strlcpy(s->artist, text, sizeof(s->artist));
        aw_strlcpy(s->title, dash + 3, sizeof(s->title));
        trim(s->artist);
        trim(s->title);
    } else {
        aw_strlcpy(s->title, text, sizeof(s->title));
        aw_strlcpy(s->artist, s->station, sizeof(s->artist));
    }
    s->info_changed = 1;
}

/* split raw stream bytes into audio (to the ring) and metadata */
static void feed_raw(struct Source *s, const UBYTE *d, LONG n)
{
    LONG i = 0;
    if (s->metaint <= 0) {
        ring_put(s, d, n);
        return;
    }
    while (i < n) {
        if (s->metastate == 0) {
            LONG take = n - i;
            if (take > s->metaleft) take = s->metaleft;
            ring_put(s, d + i, take);
            i += take;
            s->metaleft -= take;
            if (s->metaleft == 0) s->metastate = 1;
        } else if (s->metastate == 1) {
            s->metalen = d[i++] * 16;
            s->metapos = 0;
            if (s->metalen == 0) {
                s->metastate = 0;
                s->metaleft = s->metaint;
            } else
                s->metastate = 2;
        } else {
            LONG take = n - i;
            if (take > s->metalen - s->metapos) take = s->metalen - s->metapos;
            if (s->metapos + take <= 4096)
                CopyMem((APTR)(d + i), s->metabuf + s->metapos, take);
            i += take;
            s->metapos += take;
            if (s->metapos >= s->metalen) {
                s->metabuf[s->metalen < 4096 ? s->metalen : 4096] = 0;
                parse_meta(s);
                s->metastate = 0;
                s->metaleft = s->metaint;
            }
        }
    }
}

/* read whatever the socket has right now. Returns bytes, 0 nothing,
   SRC_EOF on close, SRC_ERR */
static LONG pump(struct Source *s)
{
    UBYTE tmp[4096];
    LONG total = 0;
    for (;;) {
        LONG room = s->rsize - s->rcount, n;
        if (room < 4096 + 16) { aw_net_want = 0; break; }   /* leave room for one chunk */
        n = c_recv(s->sock, s->ssl, tmp, sizeof(tmp));
        if (n == 0) { s->eof = 1; return total ? total : SRC_EOF; }
        if (n < 0) {
            if (n == -1) { aw_net_want = 1; break; }
            if (total) break;
            aw_strlcpy(s->error, "Connection lost", sizeof(s->error));
            return SRC_ERR;
        }
        aw_net_rx++;
        feed_raw(s, tmp, n);
        total += n;
    }
    return total;
}

static void header_value(char *dst, LONG size, const char *headers, const char *name)
{
    const char *p = headers;
    int ln = strlen(name);
    dst[0] = 0;
    while (p && *p) {
        if (strnicmp_aw(p, name, ln) == 0 && p[ln] == ':') {
            const char *v = p + ln + 1, *e;
            LONG l;
            while (*v == ' ' || *v == '\t') v++;
            e = v;
            while (*e && *e != '\r' && *e != '\n') e++;
            l = e - v;
            if (l >= size) l = size - 1;
            CopyMem((APTR)v, dst, l);
            dst[l] = 0;
            return;
        }
        p = strchr(p, '\n');
        if (p) p++;
    }
}

/* find the first stream address in a .pls or .m3u body */
static int playlist_first_url(const char *body, char *out, LONG size)
{
    const char *p = body;
    while (p && *p) {
        const char *line = p, *e;
        const char *v = line;
        LONG l;
        e = line;
        while (*e && *e != '\r' && *e != '\n') e++;
        if (strnicmp_aw(line, "File", 4) == 0) {
            v = strchr(line, '=');
            v = (v && v < e) ? v + 1 : e;
        }
        while (*v == ' ') v++;
        if (strnicmp_aw(v, "http://", 7) == 0 || strnicmp_aw(v, "https://", 8) == 0) {
            l = e - v;
            if (l >= size) l = size - 1;
            CopyMem((APTR)v, out, l);
            out[l] = 0;
            trim(out);
            return 1;
        }
        p = e;
        while (*p == '\r' || *p == '\n') p++;
    }
    return 0;
}

static int net_open(struct Source *s, const char *location, ULONG sigmask)
{
    char cur[AW_URL];
    char *buf;
    int hops, result = SRC_ERR;

    if (!net_init(s)) return SRC_ERR;

    buf = AllocVec(8192 + 1, MEMF_ANY);
    if (!buf) { aw_strlcpy(s->error, "Out of memory", sizeof(s->error)); return SRC_ERR; }
    aw_strlcpy(cur, location, sizeof(cur));

    for (hops = 0; hops < 6; hops++) {
        struct Url url;
        char req[1024], value[256];
        LONG sock, got = 0, hdrlen = 0, status;
        char *hend = NULL;
        int want_list;
        APTR ssl = NULL;

        if (!parse_url(cur, &url, s->error)) break;
        sock = tcp_connect(s, &url, sigmask);
        if (sock < 0) { result = sock; break; }
        if (url.tls) {
            int intr;
            ssl = tls_start(s, sock, url.host, sigmask, &intr);
            if (!ssl) {
                CloseSocket(sock);
                result = intr ? SRC_INTR : SRC_ERR;
                break;
            }
        }

        strcpy(req, "GET ");
        strncat(req, url.path, 400);
        strcat(req, " HTTP/1.0\r\nHost: ");
        strcat(req, url.host);
        strcat(req, "\r\nUser-Agent: AmiWave/" AW_VERSION " (AmigaOS)\r\n"
                    "Accept: */*\r\nIcy-MetaData: 1\r\nConnection: close\r\n\r\n");
        if ((result = send_all(sock, ssl, req, strlen(req), sigmask)) != 1) {
            if (result != SRC_INTR) aw_strlcpy(s->error, "Can't send request", sizeof(s->error));
            c_close(sock, ssl);
            break;
        }

        /* read the response headers */
        for (;;) {
            LONG n;
            int w = c_wait(sock, ssl, READ_TIMEOUT, sigmask);
            if (w != 1) {
                result = (w == SRC_INTR) ? SRC_INTR : SRC_ERR;
                if (w == 0) aw_strlcpy(s->error, "Server did not answer", sizeof(s->error));
                break;
            }
            n = c_recv(sock, ssl, buf + got, 8192 - got);
            if (n <= 0) {
                if (n == -1) continue;
                break;
            }
            got += n;
            buf[got] = 0;
            hend = strstr(buf, "\r\n\r\n");
            if (hend) { hdrlen = hend - buf + 4; break; }
            hend = strstr(buf, "\n\n");
            if (hend) { hdrlen = hend - buf + 2; break; }
            if (got >= 8192) break;
        }
        if (!hdrlen) {
            c_close(sock, ssl);
            if (result != SRC_INTR) {
                if (!s->error[0]) aw_strlcpy(s->error, "Bad answer from server", sizeof(s->error));
                result = SRC_ERR;
            }
            break;
        }

        /* status line: "HTTP/1.x 200 OK" or "ICY 200 OK" */
        {
            const char *sp = strchr(buf, ' ');
            status = sp ? atol_aw(sp + 1) : 0;
        }

        if (status >= 300 && status < 400) {
            header_value(value, sizeof(value), buf, "Location");
            c_close(sock, ssl);
            if (!value[0]) { aw_strlcpy(s->error, "Bad redirect", sizeof(s->error)); break; }
            if (value[0] == '/') {          /* relative redirect */
                char tmp[AW_URL];
                strcpy(tmp, url.tls ? "https://" : "http://");
                strcat(tmp, url.host);
                if (url.port != (url.tls ? 443 : 80)) {
                    char pb[8];
                    int pv = url.port, k = 6;
                    pb[7] = 0;
                    do { pb[k--] = '0' + pv % 10; pv /= 10; } while (pv && k >= 0);
                    pb[k] = ':';
                    strcat(tmp, pb + k);
                }
                strncat(tmp, value, sizeof(tmp) - strlen(tmp) - 1);
                aw_strlcpy(cur, tmp, sizeof(cur));
            } else
                aw_strlcpy(cur, value, sizeof(cur));
            continue;
        }
        if (status != 200) {
            c_close(sock, ssl);
            aw_strlcpy(s->error, "Server error ", sizeof(s->error));
            {
                char num[8];
                int k = 6, v = (int)status;
                num[7] = 0;
                do { num[k--] = '0' + v % 10; v /= 10; } while (v && k >= 0);
                strcat(s->error, num + k + 1);
            }
            break;
        }

        header_value(value, sizeof(value), buf, "Content-Type");
        want_list = stristr_aw(value, "scpls") || stristr_aw(value, "mpegurl") ||
                    ends_with_i(cur, ".pls") || ends_with_i(cur, ".m3u") || ends_with_i(cur, ".m3u8");
        if (want_list && !stristr_aw(value, "audio/mpeg")) {
            /* read the (small) playlist body and follow its first entry */
            LONG n;
            for (;;) {
                int w;
                if (got >= 8192) break;
                w = c_wait(sock, ssl, READ_TIMEOUT, sigmask);
                if (w != 1) break;
                n = c_recv(sock, ssl, buf + got, 8192 - got);
                if (n == 0) break;
                if (n < 0) { if (n == -1) continue; break; }
                got += n;
            }
            buf[got] = 0;
            c_close(sock, ssl);
            if (!playlist_first_url(buf + hdrlen, cur, sizeof(cur))) {
                aw_strlcpy(s->error, "Playlist has no stream address", sizeof(s->error));
                break;
            }
            continue;
        }
        if (stristr_aw(value, "aac") || stristr_aw(value, "opus") ||
            (!src_other_codecs && (stristr_aw(value, "ogg") || stristr_aw(value, "flac")))) {
            c_close(sock, ssl);
            aw_strlcpy(s->error, "Stream is not MP3 (", sizeof(s->error));
            value[60] = 0;
            strcat(s->error, value);
            strcat(s->error, ")");
            break;
        }

        header_value(value, sizeof(value), buf, "icy-metaint");
        s->metaint = atol_aw(value);
        s->metaleft = s->metaint;
        header_value(value, sizeof(value), buf, "icy-br");
        s->bitrate = atol_aw(value);
        header_value(value, sizeof(value), buf, "icy-name");
        if (looks_utf8((UBYTE *)value, strlen(value)))
            utf8_to_latin1(s->station, (UBYTE *)value, strlen(value), sizeof(s->station));
        else
            aw_strlcpy(s->station, value, sizeof(s->station));
        trim(s->station);
        if (s->station[0]) {
            aw_strlcpy(s->artist, s->station, sizeof(s->artist));
            s->info_changed = 1;
        }

        s->ring = AllocVec(RING_SIZE, MEMF_ANY);
        if (!s->ring) {
            c_close(sock, ssl);
            aw_strlcpy(s->error, "Out of memory", sizeof(s->error));
            break;
        }
        s->rsize = RING_SIZE;
        s->sock = sock;
        s->ssl = ssl;
        if (got > hdrlen) feed_raw(s, (UBYTE *)buf + hdrlen, got - hdrlen);
        result = 0;
        break;
    }
    if (hops >= 6) aw_strlcpy(s->error, "Too many redirects", sizeof(s->error));
    FreeVec(buf);
    return result;
}

/* ------------------------------------------------------------------ */
/* public                                                               */
/* ------------------------------------------------------------------ */

int src_open(struct Source *s, const char *location, ULONG sigmask)
{
    memset(s, 0, sizeof(*s));
    s->sock = -1;

    if (strnicmp_aw(location, "http://", 7) == 0 || strnicmp_aw(location, "https://", 8) == 0) {
        s->is_net = 1;
        return net_open(s, location, sigmask);
    }

    s->fh = Open((STRPTR)location, MODE_OLDFILE);
    if (!s->fh) {
        aw_strlcpy(s->error, "Can't open ", sizeof(s->error));
        strncat(s->error, src_display_name(location), sizeof(s->error) - 12);
        return SRC_ERR;
    }
    read_tags(s);
    if (!s->title[0]) {
        /* fall back to the file name without its extension */
        char *dot;
        aw_strlcpy(s->title, src_display_name(location), sizeof(s->title));
        dot = strrchr(s->title, '.');
        if (dot && dot != s->title) *dot = 0;
    }
    s->info_changed = 1;
    return 0;
}

static LONG net_poll(struct Source *s, UBYTE *buf, LONG len, ULONG sigmask, int wait)
{
    for (;;) {
        LONG r = 0;
        if (!s->eof) r = pump(s);
        if (r == SRC_ERR && s->rcount == 0) return SRC_ERR;
        if (s->rcount > 0) return ring_get(s, buf, len);
        if (s->eof) return SRC_EOF;
        if (!wait) return SRC_WAIT;
        aw_player_where = "waiting for the stream";
        r = c_wait(s->sock, s->ssl, READ_TIMEOUT, sigmask);
        aw_player_where = NULL;
        if (r == SRC_INTR) return SRC_INTR;
        if (r == 0) {
            aw_strlcpy(s->error, "Stream timed out", sizeof(s->error));
            return SRC_ERR;
        }
        if (r < 0) {
            aw_strlcpy(s->error, "Network error", sizeof(s->error));
            return SRC_ERR;
        }
    }
}

LONG src_read(struct Source *s, UBYTE *buf, LONG len, ULONG sigmask)
{
    return s->is_net ? net_poll(s, buf, len, sigmask, 1) : file_read(s, buf, len);
}

LONG src_poll(struct Source *s, UBYTE *buf, LONG len, ULONG sigmask, int wait)
{
    return s->is_net ? net_poll(s, buf, len, sigmask, wait) : file_poll(s, buf, len, sigmask, wait);
}

LONG src_prefill(struct Source *s, ULONG sigmask)
{
    LONG r;
    if (!s->is_net) return 0;
    if (s->eof) return SRC_EOF;
    r = c_wait(s->sock, s->ssl, 1, sigmask);
    if (r == SRC_INTR) return SRC_INTR;
    if (r < 0) return SRC_ERR;
    r = pump(s);
    if (r == SRC_ERR) return SRC_ERR;
    return s->rcount;            /* caller checks s->eof */
}

int src_rcvbuf_kb = 32;            /* Settings > Network receive window */

/* takes in whatever the network has brought, without waiting: the player
   calls it while it plays, so the socket is emptied often and the server
   keeps sending at full speed, not only when the decoder wants more */
LONG src_pump(struct Source *s)
{
    if (s->is_net && !s->eof && s->sock >= 0 && s->ring) return pump(s);
    return 0;
}

LONG src_buffered(struct Source *s)
{
    return s->rcount;
}

void src_close(struct Source *s)
{
    if (s->is_net) aw_net_want = 0;
    async_free(s);
    if (s->fh) { Close(s->fh); s->fh = 0; }
    if (s->sock >= 0 && SocketBase) c_close(s->sock, s->ssl);
    s->ssl = NULL;
    s->sock = -1;
    if (s->ring) { FreeVec(s->ring); s->ring = NULL; }
}
