/*
 * AmiWave - internet radio directory (radio-browser.info)
 *
 * The same free directory Battery Buddy uses: no key, lists Shoutcast and
 * Icecast stations. A search runs in a small process of its own, so the
 * window stays usable while the answer arrives; it has its own
 * bsdsocket.library base because sockets belong to the task that opened
 * the library (the player has its own).
 *
 * Only stations AmiWave can play are kept: MP3, over plain http://.
 */
#include "awversion.h"
#include "platform.h"
#include <exec/types.h>
#include <exec/memory.h>
#include <string.h>
#include "radio.h"
#include "translit.h"

#ifndef RADIO_HOSTTEST
#include <dos/dos.h>
#include <dos/dostags.h>
#include <proto/exec.h>
#include <proto/dos.h>

/* our own socket library base, apart from the player's */
#define SocketBase aw_radio_socketbase
#define ISocket    aw_radio_isocket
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
#include "shared.h"

struct Library *aw_radio_socketbase = NULL;
#ifdef __amigaos4__
struct SocketIFace *aw_radio_isocket = NULL;
#endif
#else
#include <stdio.h>
#include <stdlib.h>
#define AllocVec(n, f) calloc(1, n)
#define FreeVec free
#define MEMF_PUBLIC 0
#define MEMF_CLEAR 0
static void aw_strlcpy(char *d, const char *s, long n) { strncpy(d, s, n - 1); d[n - 1] = 0; }
#endif

#define MAX_BODY  (1536L * 1024)

int radio_https_ok;         /* AmiSSL is there: keep https:// stations too */

/* ------------------------------------------------------------------ */
/* JSON: just enough for radio-browser's array of station objects       */
/* ------------------------------------------------------------------ */

static const char *ws(const char *p) { while (*p == ' ' || *p == '\t' || *p == '\r' || *p == '\n') p++; return p; }

static int hexv(int c)
{
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    return -1;
}

/* p at the opening quote. Copies the text as Latin-1 (what Amiga fonts
   show): escapes decoded, UTF-8 folded, anything else becomes '?'.
   Returns the position after the closing quote, NULL if malformed. */
static const char *jstr(const char *p, char *out, int max)
{
    int n = 0;
    if (*p != '"') return NULL;
    p++;
    while (*p && *p != '"') {
        unsigned long c;
        if (*p == '\\') {
            p++;
            switch (*p) {
            case 'n': case 'r': case 't': c = ' '; p++; break;
            case 'b': case 'f': c = ' '; p++; break;
            case 'u': {
                int k, v = 0;
                for (k = 1; k <= 4; k++) { int h = hexv((unsigned char)p[k]); if (h < 0) return NULL; v = v * 16 + h; }
                c = (unsigned long)v;
                p += 5;
                break;
            }
            case 0: return NULL;
            default: c = (unsigned char)*p++; break;
            }
        } else {
            unsigned char b = (unsigned char)*p;
            if (b < 0x80) { c = b; p++; }
            else if ((b & 0xE0) == 0xC0 && (p[1] & 0xC0) == 0x80) { c = ((b & 0x1F) << 6) | (p[1] & 0x3F); p += 2; }
            else if ((b & 0xF0) == 0xE0 && (p[1] & 0xC0) == 0x80 && (p[2] & 0xC0) == 0x80) {
                c = ((unsigned long)(b & 0x0F) << 12) | ((p[1] & 0x3F) << 6) | (p[2] & 0x3F); p += 3;
            } else if ((b & 0xF8) == 0xF0 && (p[1] & 0xC0) == 0x80 && (p[2] & 0xC0) == 0x80 && (p[3] & 0xC0) == 0x80) {
                c = 0x10000; p += 4;
            } else { c = b; p++; }          /* not UTF-8 after all: take it as Latin-1 */
        }
        if (c == 0x2018 || c == 0x2019) c = '\'';
        else if (c == 0x201C || c == 0x201D) c = '"';
        else if (c == 0x2013 || c == 0x2014) c = '-';
        else if (c < 32 || (c >= 0x7F && c < 0xA0)) c = ' ';
        else if (c > 0xFF) {
            /* Cyrillic, Greek, accented Latin: spelled in Latin letters */
            char t[5];
            int k = aw_translit(c, t), j;
            if (k < 0) continue;
            if (k > 0) {
                for (j = 0; j < k; j++) if (out && n < max - 1) out[n++] = t[j];
                continue;
            }
            c = '?';
        }
        if (out && n < max - 1) out[n++] = (char)c;
    }
    if (*p != '"') return NULL;
    if (out) out[n] = 0;
    return p + 1;
}

static const char *jskip(const char *p, int depth)
{
    p = ws(p);
    if (depth > 20) return NULL;
    if (*p == '"') return jstr(p, NULL, 0);
    if (*p == '{' || *p == '[') {
        char close = *p == '{' ? '}' : ']';
        p = ws(p + 1);
        if (*p == close) return p + 1;
        for (;;) {
            if (close == '}') {
                p = jstr(ws(p), NULL, 0);
                if (!p) return NULL;
                p = ws(p);
                if (*p != ':') return NULL;
                p++;
            }
            p = jskip(p, depth + 1);
            if (!p) return NULL;
            p = ws(p);
            if (*p == ',') { p++; continue; }
            if (*p == close) return p + 1;
            return NULL;
        }
    }
    /* number, true, false, null */
    while (*p && *p != ',' && *p != '}' && *p != ']' && *p != ' ' && *p != '\n' && *p != '\r' && *p != '\t') p++;
    return p;
}

static int starts_i(const char *s, const char *pre)
{
    while (*pre) {
        int a = (unsigned char)*s++, b = (unsigned char)*pre++;
        if (a >= 'A' && a <= 'Z') a += 32;
        if (b >= 'A' && b <= 'Z') b += 32;
        if (a != b) return 0;
    }
    return 1;
}

static int eq_i(const char *a, const char *b)
{
    for (;; a++, b++) {
        int x = (unsigned char)*a, y = (unsigned char)*b;
        if (x >= 'A' && x <= 'Z') x += 32;
        if (y >= 'A' && y <= 'Z') y += 32;
        if (x != y) return 0;
        if (!x) return 1;
    }
}

static void trim(char *s)
{
    char *a = s, *e;
    while (*a == ' ') a++;
    if (a != s) memmove(s, a, strlen(a) + 1);
    e = s + strlen(s);
    while (e > s && e[-1] == ' ') *--e = 0;
}

/* fills r->st from the JSON body; returns how many were kept */
int radio_parse(struct RadioResult *r, const char *body)
{
    const char *p = ws(body);
    r->n = 0;
    if (*p != '[') return 0;
    p = ws(p + 1);
    while (*p == '{' && r->n < RADIO_MAX) {
        struct Station st;
        char key[24], url[RADIO_URL], url2[RADIO_URL], cc[8], codec[16], br[12], tags[48];
        int keep;
        memset(&st, 0, sizeof(st));
        url[0] = url2[0] = cc[0] = codec[0] = br[0] = tags[0] = 0;
        p = ws(p + 1);
        while (*p == '"') {
            p = jstr(p, key, sizeof(key));
            if (!p) return r->n;
            p = ws(p);
            if (*p != ':') return r->n;
            p = ws(p + 1);
            if (*p == '"') {
                char *dst = NULL;
                int dmax = 0;
                if (!strcmp(key, "name")) { dst = st.name; dmax = sizeof(st.name); }
                else if (!strcmp(key, "url_resolved")) { dst = url; dmax = sizeof(url); }
                else if (!strcmp(key, "url")) { dst = url2; dmax = sizeof(url2); }
                else if (!strcmp(key, "countrycode")) { dst = cc; dmax = sizeof(cc); }
                else if (!strcmp(key, "codec")) { dst = codec; dmax = sizeof(codec); }
                else if (!strcmp(key, "tags")) { dst = tags; dmax = sizeof(tags); }
                p = jstr(p, dst, dmax);
            } else if (!strcmp(key, "bitrate")) {
                int k = 0;
                while ((*p >= '0' && *p <= '9') && k < (int)sizeof(br) - 1) br[k++] = *p++;
                br[k] = 0;
                p = jskip(p, 1);
            } else
                p = jskip(p, 1);
            if (!p) return r->n;
            p = ws(p);
            if (*p == ',') p = ws(p + 1);
        }
        if (*p != '}') return r->n;
        p = ws(p + 1);
        if (*p == ',') p = ws(p + 1);

        /* playable here? MP3 over plain http */
        trim(st.name);
        keep = st.name[0] && (codec[0] == 0 || eq_i(codec, "MP3"));
        if (starts_i(url, "http://")) aw_strlcpy(st.url, url, sizeof(st.url));
        else if (starts_i(url2, "http://")) aw_strlcpy(st.url, url2, sizeof(st.url));
        else if (radio_https_ok && starts_i(url, "https://")) aw_strlcpy(st.url, url, sizeof(st.url));
        else if (radio_https_ok && starts_i(url2, "https://")) aw_strlcpy(st.url, url2, sizeof(st.url));
        else keep = 0;
        if (keep) {
            int i;
            for (i = 0; i < r->n; i++)
                if (eq_i(r->st[i].name, st.name) || !strcmp(r->st[i].url, st.url)) { keep = 0; break; }
        }
        if (!keep) continue;
        {   /* "US  128k  pop" */
            char *e;
            st.info[0] = 0;
            if (cc[0]) { aw_strlcpy(st.info, cc, sizeof(st.info)); strcat(st.info, "  "); }
            if (br[0] && br[0] != '0') { strncat(st.info, br, sizeof(st.info) - strlen(st.info) - 6); strcat(st.info, "k  "); }
            e = strchr(tags, ',');
            if (e) *e = 0;
            trim(tags);
            strncat(st.info, tags, sizeof(st.info) - strlen(st.info) - 1);
            trim(st.info);

        }
        r->st[r->n++] = st;
    }
    return r->n;
}

#ifndef RADIO_HOSTTEST
/* ------------------------------------------------------------------ */
/* HTTP, in the search process                                          */
/* ------------------------------------------------------------------ */

#define AW_EWOULDBLOCK 35
#define AW_EINPROGRESS 36
#define TIMEOUT        10

static const char *const hosts[] = {
    "de1.api.radio-browser.info", "nl1.api.radio-browser.info",
    "at1.api.radio-browser.info", "fi1.api.radio-browser.info",
    "all.api.radio-browser.info"
};

static struct {
    struct Task *gui;
    ULONG gui_mask;
    struct Process *proc;
    volatile int busy;
    volatile int fresh;     /* a finished search the window hasn't taken yet */
    char path[400];
    struct RadioResult *res;          /* filled by the process */
} R;

/* 1 ready, 0 timeout or error, -1 told to stop (Ctrl-C) */
static int waitsock(LONG s, int wr)
{
    fd_set fds;
    ULONG sigs = SIGBREAKF_CTRL_C;
    LONG r;
#if defined(__MORPHOS__) || defined(__AROS__)
    struct timeval tv;      /* MorphOS's WaitSelect takes a real struct timeval (64-bit seconds) */
    tv.tv_sec = TIMEOUT; tv.tv_usec = 0;
#else
    ULONG tv[2];
    tv[0] = TIMEOUT; tv[1] = 0;
#endif
    FD_ZERO(&fds);
    FD_SET(s, &fds);
#if defined(__MORPHOS__) || defined(__AROS__)
    r = WaitSelect(s + 1, wr ? NULL : &fds, wr ? &fds : NULL, NULL, &tv, &sigs);
#else
    r = WaitSelect(s + 1, wr ? NULL : (APTR)&fds, wr ? (APTR)&fds : NULL, NULL, (APTR)tv, &sigs);
#endif
    if (sigs & SIGBREAKF_CTRL_C) return -1;
    return r > 0 ? 1 : 0;
}

/* GET http://host/path into a new buffer (the body only, de-chunked).
   Returns the body length, or -1 (err filled), -2 stopped. */
static LONG http_get(const char *host, const char *path, char **body, char *err)
{
    struct hostent *he;
    struct sockaddr_in sa;
    LONG s, one = 1, got = 0, r;
    char *buf, req[600];
    char *hdr_end, *b;

    *body = NULL;
    he = gethostbyname((STRPTR)host);
    if (!he || !he->h_addr_list || !he->h_addr_list[0]) { aw_strlcpy(err, "Can't find the directory server", 80); return -1; }
    s = socket(AF_INET, SOCK_STREAM, 0);
    if (s < 0) { aw_strlcpy(err, "No socket", 80); return -1; }
    IoctlSocket(s, FIONBIO, (APTR)&one);
    memset(&sa, 0, sizeof(sa));
    sa.sin_len = sizeof(sa);
    sa.sin_family = AF_INET;
    sa.sin_port = htons(80);
    CopyMem(he->h_addr_list[0], &sa.sin_addr, 4);
    if (connect(s, (struct sockaddr *)&sa, sizeof(sa)) < 0) {
        LONG e = Errno();
        if (e != AW_EINPROGRESS && e != AW_EWOULDBLOCK) { CloseSocket(s); aw_strlcpy(err, "Connection refused", 80); return -1; }
        r = waitsock(s, 1);
        if (r <= 0) { CloseSocket(s); aw_strlcpy(err, "The directory doesn't answer", 80); return r < 0 ? -2 : -1; }
        {
            LONG soerr = 0, len = sizeof(soerr);
            getsockopt(s, SOL_SOCKET, SO_ERROR, &soerr, (APTR)&len);
            if (soerr) { CloseSocket(s); aw_strlcpy(err, "Can't connect to the directory", 80); return -1; }
        }
    }
    strcpy(req, "GET ");
    strncat(req, path, 420);
    strcat(req, " HTTP/1.0\r\nHost: ");
    strncat(req, host, 60);
    strcat(req, "\r\nUser-Agent: AmiWave/" AW_VERSION "\r\nAccept: application/json\r\nConnection: close\r\n\r\n");
    {
        const char *q = req;
        LONG left = strlen(req);
        while (left > 0) {
            LONG n = send(s, (APTR)q, left, 0);
            if (n < 0) {
                if (Errno() == AW_EWOULDBLOCK) { r = waitsock(s, 1); if (r <= 0) { CloseSocket(s); return r < 0 ? -2 : -1; } continue; }
                CloseSocket(s); aw_strlcpy(err, "Send failed", 80); return -1;
            }
            q += n; left -= n;
        }
    }
    buf = AllocVec(MAX_BODY + 1, MEMF_PUBLIC);
    if (!buf) { CloseSocket(s); aw_strlcpy(err, "Out of memory", 80); return -1; }
    for (;;) {
        LONG n;
        if (got >= MAX_BODY) break;
        n = recv(s, buf + got, MAX_BODY - got, 0);
        if (n > 0) { got += n; continue; }
        if (n == 0) break;
        if (Errno() == AW_EWOULDBLOCK) {
            r = waitsock(s, 0);
            if (r < 0) { CloseSocket(s); FreeVec(buf); return -2; }
            if (r == 0) break;
            continue;
        }
        break;
    }
    CloseSocket(s);
    buf[got] = 0;

    hdr_end = strstr(buf, "\r\n\r\n");
    if (!hdr_end || strncmp(buf, "HTTP/1.", 7) || strncmp(buf + 9, "200", 3)) {
        FreeVec(buf);
        aw_strlcpy(err, "The directory gave an error", 80);
        return -1;
    }
    *hdr_end = 0;
    b = hdr_end + 4;
    {   /* chunked, in case the server answers HTTP/1.1 anyway */
        const char *h = buf;
        int chunked = 0;
        while ((h = strchr(h, '\n')) != NULL) {
            h++;
            if (starts_i(h, "transfer-encoding:") && strstr(h, "chunked")) chunked = 1;
        }
        if (chunked) {
            char *in = b, *out = b;
            for (;;) {
                long len = 0;
                int hv;
                while ((hv = hexv((unsigned char)*in)) >= 0) { len = len * 16 + hv; in++; }
                in = strstr(in, "\r\n");
                if (!in || len <= 0) break;
                in += 2;
                if (in + len > buf + got) len = buf + got - in;
                memmove(out, in, len);
                out += len;
                in += len;
                if (in[0] == '\r' && in[1] == '\n') in += 2;
            }
            *out = 0;
        }
    }
    memmove(buf, b, strlen(b) + 1);
    *body = buf;
    return strlen(buf);
}

static void search_entry(void)
{
    struct RadioResult *res = R.res;
    char *body = NULL;
    int i;
    res->error[0] = 0;
    res->n = 0;
    SocketBase = OpenLibrary((STRPTR)"bsdsocket.library", 4);
#ifdef __amigaos4__
    if (SocketBase) ISocket = (struct SocketIFace *)GetInterface(SocketBase, "main", 1, NULL);
    if (SocketBase && !ISocket) { CloseLibrary(SocketBase); SocketBase = NULL; }
#endif
    if (!SocketBase) aw_strlcpy(res->error, "No TCP/IP stack running", sizeof(res->error));
    else {
        for (i = 0; i < (int)(sizeof(hosts) / sizeof(hosts[0])); i++) {
            LONG n = http_get(hosts[i], R.path, &body, res->error);
            if (n == -2) { aw_strlcpy(res->error, "Stopped", sizeof(res->error)); break; }
            if (n > 0 && body) {
                radio_parse(res, body);
                res->error[0] = 0;
                if (!res->n) aw_strlcpy(res->error, "Nothing found that AmiWave can play", sizeof(res->error));
                break;
            }
            if (body) { FreeVec(body); body = NULL; }
        }
        if (body) FreeVec(body);
#ifdef __amigaos4__
        if (ISocket) DropInterface((struct Interface *)ISocket);
        ISocket = NULL;
#endif
        CloseLibrary(SocketBase);
        SocketBase = NULL;
    }
    Forbid();               /* we are gone before the GUI can unload us */
    R.fresh = 1;            /* a result for the window to take, once */
    R.busy = 0;
    R.proc = NULL;
    Signal(R.gui, R.gui_mask);
}

static void enc(char *d, int max, const char *s)
{
    static const char hx[] = "0123456789ABCDEF";
    int n = strlen(d);
    for (; *s && n < max - 7; s++) {
        unsigned char c = (unsigned char)*s;
        if ((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '-' || c == '_' || c == '.') d[n++] = c;
        else if (c < 0x80) { d[n++] = '%'; d[n++] = hx[c >> 4]; d[n++] = hx[c & 15]; }
        else {      /* Latin-1 to UTF-8 */
            unsigned char a = 0xC0 | (c >> 6), b = 0x80 | (c & 0x3F);
            d[n++] = '%'; d[n++] = hx[a >> 4]; d[n++] = hx[a & 15];
            d[n++] = '%'; d[n++] = hx[b >> 4]; d[n++] = hx[b & 15];
        }
    }
    d[n] = 0;
}

BOOL radio_search(int kind, const char *what, struct RadioResult *res, struct Task *gui, ULONG gui_mask)
{
    if (R.busy) return FALSE;
    strcpy(R.path, "/json/stations/search?codec=MP3&hidebroken=true&order=votes&reverse=true&limit=200");
    if (kind == RADIO_TAG && what && *what) { strcat(R.path, "&tag="); enc(R.path, sizeof(R.path), what); }
    else if (kind == RADIO_NAME && what && *what) { strcat(R.path, "&name="); enc(R.path, sizeof(R.path), what); }
    R.res = res;
    R.gui = gui;
    R.gui_mask = gui_mask;
    R.fresh = 0;
    R.busy = 1;
    R.proc = CreateNewProcTags(NP_Entry, AWT search_entry,
#ifdef __MORPHOS__
                               NP_CodeType, CODETYPE_PPC,      /* else MorphOS runs it as 68k code */
#endif
                               NP_Name, AWT "AmiWave Radio",
                               NP_StackSize, 32768,
                               NP_Priority, 0,
                               TAG_DONE);
    if (!R.proc) { R.busy = 0; aw_strlcpy(res->error, "Can't start the search", sizeof(res->error)); return FALSE; }
    return TRUE;
}

BOOL radio_busy(void) { return R.busy != 0; }

/* TRUE once per finished search: a signal alone can come from elsewhere
   (WarpOS's async RunPPC, for one) */
BOOL radio_take(void)
{
    if (R.busy || !R.fresh) return FALSE;
    R.fresh = 0;
    return TRUE;
}

void radio_stop(void)
{
    while (R.busy) {
        Forbid();
        if (R.proc) Signal(&R.proc->pr_Task, SIGBREAKF_CTRL_C);
        Permit();
        Delay(5);
    }
}
#endif
