/* AmiWave desktop: text helpers (Latin-1 for the fonts, UTF-8 for the system) */
#include <string.h>
#include "aw.h"
#include "translit.h"

void aw_strlcpy(char *dst, const char *src, long size)
{
    long i;
    if (size <= 0) return;
    for (i = 0; i < size - 1 && src[i]; i++) dst[i] = src[i];
    dst[i] = 0;
}

void aw_trim(char *s)
{
    long n = (long)strlen(s), i = 0;
    while (n > 0 && (s[n - 1] == ' ' || s[n - 1] == '\t' || s[n - 1] == '\r' || s[n - 1] == '\n')) s[--n] = 0;
    while (s[i] == ' ' || s[i] == '\t') i++;
    if (i) memmove(s, s + i, (size_t)(n - i + 1));
}

static int lower(int c) { return (c >= 'A' && c <= 'Z') ? c + 32 : c; }

int aw_strnicmp(const char *a, const char *b, int n)
{
    int i;
    for (i = 0; i < n; i++) {
        int x = lower((unsigned char)a[i]), y = lower((unsigned char)b[i]);
        if (x != y) return x - y;
        if (!x) return 0;
    }
    return 0;
}

const char *aw_stristr(const char *h, const char *n)
{
    int l = (int)strlen(n);
    for (; *h; h++) if (!aw_strnicmp(h, n, l)) return h;
    return NULL;
}

static long put_cp(char *dst, long o, long dsize, unsigned long cp)
{
    char t[5];
    int k, j;
    if (cp < 256) { dst[o++] = (char)cp; return o; }
    if (cp == 0x2019 || cp == 0x2018) { dst[o++] = '\''; return o; }
    if (cp == 0x201C || cp == 0x201D) { dst[o++] = '"'; return o; }
    if (cp == 0x2013 || cp == 0x2014) { dst[o++] = '-'; return o; }
    if (cp == 0x2026) { if (o < dsize - 3) { dst[o++] = '.'; dst[o++] = '.'; dst[o++] = '.'; } return o; }
    k = aw_translit(cp, t);
    if (k < 0) return o;
    if (k == 0) { t[0] = '?'; k = 1; }
    for (j = 0; j < k && o < dsize - 1; j++) dst[o++] = t[j];
    return o;
}

void aw_utf8_to_latin1(char *dst, const unsigned char *src, long len, long dsize)
{
    long i = 0, o = 0;
    while (i < len && o < dsize - 1) {
        unsigned char c = src[i];
        if (c == 0) break;
        if (c < 0x80) { dst[o++] = (char)c; i++; }
        else if ((c & 0xE0) == 0xC0 && i + 1 < len) {
            o = put_cp(dst, o, dsize, ((unsigned long)(c & 0x1F) << 6) | (src[i + 1] & 0x3F));
            i += 2;
        } else if ((c & 0xF0) == 0xE0 && i + 2 < len) {
            o = put_cp(dst, o, dsize, ((unsigned long)(c & 0x0F) << 12) | ((src[i + 1] & 0x3F) << 6) | (src[i + 2] & 0x3F));
            i += 3;
        } else if ((c & 0xF8) == 0xF0) { dst[o++] = '?'; i += 4; }
        else { dst[o++] = (char)c; i++; }
    }
    dst[o] = 0;
}

int aw_looks_utf8(const unsigned char *s, long len)
{
    long i;
    int multi = 0;
    for (i = 0; i < len && s[i]; i++) {
        if (s[i] < 0x80) continue;
        if ((s[i] & 0xE0) == 0xC0 && i + 1 < len && (s[i + 1] & 0xC0) == 0x80) { multi = 1; i++; continue; }
        if ((s[i] & 0xF0) == 0xE0 && i + 2 < len && (s[i + 1] & 0xC0) == 0x80 && (s[i + 2] & 0xC0) == 0x80) { multi = 1; i += 2; continue; }
        if ((s[i] & 0xF8) == 0xF0 && i + 3 < len) { multi = 1; i += 3; continue; }
        return 0;
    }
    return multi;
}

void aw_latin1_to_utf8(char *dst, const char *src, long dsize)
{
    long o = 0;
    for (; *src && o < dsize - 2; src++) {
        unsigned char c = (unsigned char)*src;
        if (c < 0x80) dst[o++] = (char)c;
        else { dst[o++] = (char)(0xC0 | (c >> 6)); dst[o++] = (char)(0x80 | (c & 0x3F)); }
    }
    dst[o] = 0;
}

const char *aw_display_name(const char *loc)
{
    const char *p = loc, *q;
    if (!aw_strnicmp(loc, "http://", 7) || !aw_strnicmp(loc, "https://", 8)) return loc;
    for (q = loc; *q; q++) if (*q == '/' || *q == '\\' || *q == ':') p = q + 1;
    return p;
}
