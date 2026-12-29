/* AmiWave desktop: the free radio-browser.info directory (MP3 stations) */
#include <stdlib.h>
#include <string.h>
#include <stdio.h>
#include "aw.h"

/* a JSON string at p (after its opening quote) into dst; returns the end */
static const char *json_str(const char *p, char *dst, long dsize)
{
    char u[1024];
    long o = 0;
    while (*p && *p != '"') {
        unsigned c = (unsigned char)*p++;
        if (c == '\\' && *p) {
            c = (unsigned char)*p++;
            if (c == 'n' || c == 't' || c == 'r') c = ' ';
            else if (c == 'u' && p[0] && p[1] && p[2] && p[3]) {
                char hx[5] = { p[0], p[1], p[2], p[3], 0 };
                unsigned cp = (unsigned)strtoul(hx, NULL, 16);
                p += 4;
                if (o < (long)sizeof(u) - 4) {
                    if (cp < 0x80) u[o++] = (char)cp;
                    else if (cp < 0x800) { u[o++] = (char)(0xC0 | (cp >> 6)); u[o++] = (char)(0x80 | (cp & 0x3F)); }
                    else { u[o++] = (char)(0xE0 | (cp >> 12)); u[o++] = (char)(0x80 | ((cp >> 6) & 0x3F)); u[o++] = (char)(0x80 | (cp & 0x3F)); }
                }
                continue;
            }
        }
        if (o < (long)sizeof(u) - 1) u[o++] = (char)c;
    }
    u[o] = 0;
    aw_utf8_to_latin1(dst, (unsigned char *)u, o, dsize);
    return *p ? p + 1 : p;
}

static void url_enc(char *dst, const char *s, long dsize)
{
    static const char hex[] = "0123456789ABCDEF";
    long o = 0;
    for (; *s && o < dsize - 4; s++) {
        unsigned char c = (unsigned char)*s;
        if ((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '-' || c == '_' || c == '.')
            dst[o++] = (char)c;
        else { dst[o++] = '%'; dst[o++] = hex[c >> 4]; dst[o++] = hex[c & 15]; }
    }
    dst[o] = 0;
}

int radio_fetch(const char *what, struct Station *out, int max, char *err, int errlen)
{
    static const char *const hosts[] = { "de1.api.radio-browser.info", "fi1.api.radio-browser.info", "nl1.api.radio-browser.info" };
    char url[512], q[256], utf[256];
    char *body = NULL;
    const char *p;
    int n = 0, h;
    long len = 0;
    if (what && *what) {
        aw_latin1_to_utf8(utf, what, sizeof(utf));
        url_enc(q, utf, sizeof(q));
    }
    for (h = 0; h < 3 && !body; h++) {
        if (what && *what)
            snprintf(url, sizeof(url), "https://%s/json/stations/search?name=%s&codec=MP3&limit=%d&hidebroken=true&order=clickcount&reverse=true", hosts[h], q, max);
        else
            snprintf(url, sizeof(url), "https://%s/json/stations/search?codec=MP3&limit=%d&hidebroken=true&order=clickcount&reverse=true", hosts[h], max);
        body = aw_http_get(url, &len);
    }
    if (!body) { aw_strlcpy(err, "The station directory didn't answer", errlen); return 0; }
    /* each station: {...} at the top level of the array */
    p = body;
    while (*p && n < max) {
        const char *o = strchr(p, '{'), *e;
        int depth = 0;
        struct Station s;
        char codec[16] = "";
        if (!o) break;
        memset(&s, 0, sizeof(s));
        e = o;
        /* the object's end, quotes respected */
        while (*e) {
            if (*e == '"') { e++; while (*e && *e != '"') { if (*e == '\\' && e[1]) e++; e++; } if (*e) e++; continue; }
            if (*e == '{') depth++;
            if (*e == '}' && --depth == 0) break;
            e++;
        }
        /* its fields */
        {
            const char *k = o + 1;
            while (k < e) {
                char key[32];
                const char *ks = strchr(k, '"');
                if (!ks || ks >= e) break;
                k = json_str(ks + 1, key, sizeof(key));
                while (k < e && (*k == ' ' || *k == ':')) k++;
                if (*k == '"') {
                    char val[512];
                    k = json_str(k + 1, val, sizeof(val));
                    if (!strcmp(key, "name")) aw_strlcpy(s.name, val, sizeof(s.name));
                    else if (!strcmp(key, "url_resolved")) aw_strlcpy(s.url, val, sizeof(s.url));
                    else if (!strcmp(key, "url") && !s.url[0]) aw_strlcpy(s.url, val, sizeof(s.url));
                    else if (!strcmp(key, "codec")) aw_strlcpy(codec, val, sizeof(codec));
                    else if (!strcmp(key, "countrycode")) aw_strlcpy(s.country, val, sizeof(s.country));
                } else {
                    if (!strcmp(key, "bitrate")) s.bitrate = atoi(k);
                    while (k < e && *k != ',') k++;
                }
                while (k < e && (*k == ',' || *k == ' ' || *k == '\n')) k++;
            }
        }
        aw_trim(s.name);
        if (s.name[0] && s.url[0] && (!codec[0] || !strcmp(codec, "MP3"))) out[n++] = s;
        p = *e ? e + 1 : e;
    }
    free(body);
    if (!n) aw_strlcpy(err, "No MP3 stations found", errlen);
    return n;
}
