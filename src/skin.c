/*
 * AmiWave - Winamp 2.x skins: reading .wsz archives, BMP pictures and the
 * viscolor.txt / pledit.txt colour files.
 */
#include <stdlib.h>
#include <string.h>
#include "skin.h"
#include "inflate.h"

static const char *const sheet_file[SKS_N] = {
    "main.bmp", "titlebar.bmp", "cbuttons.bmp", "shufrep.bmp", "posbar.bmp", "volume.bmp",
    "balance.bmp", "monoster.bmp", "playpaus.bmp", "numbers.bmp", "text.bmp",
    "eqmain.bmp", "eq_ex.bmp", "pledit.bmp"
};

static const unsigned char def_vis[24][3] = {
    {0,0,0},{24,33,41},{239,49,16},{206,41,16},{214,90,0},{214,102,0},{214,115,0},{198,123,8},
    {222,165,24},{214,181,33},{189,222,41},{148,222,33},{41,206,16},{50,190,16},{57,181,16},
    {49,156,8},{41,148,0},{24,132,8},{255,255,255},{214,214,222},{181,189,189},{160,170,175},
    {148,156,165},{150,150,150}
};

static unsigned rd16(const unsigned char *p) { return p[0] | (p[1] << 8); }
static unsigned long rd32(const unsigned char *p) { return p[0] | (p[1] << 8) | ((unsigned long)p[2] << 16) | ((unsigned long)p[3] << 24); }

static int lc(int c) { return c >= 'A' && c <= 'Z' ? c + 32 : c; }

/* ---- ZIP ---------------------------------------------------------- */

/* the file of that name (any case, in any folder of the archive), unpacked
   into a malloc()ed buffer */
unsigned char *skin_zip_get(const unsigned char *zip, long len, const char *name, long *outlen)
{
    long eocd = -1, i, p, n, k;
    if (len < 22) return NULL;
    for (i = len - 22; i >= 0 && i >= len - 22 - 65535; i--)
        if (zip[i] == 'P' && zip[i + 1] == 'K' && zip[i + 2] == 5 && zip[i + 3] == 6) { eocd = i; break; }
    if (eocd < 0) return NULL;
    n = (long)rd16(zip + eocd + 10);
    p = (long)rd32(zip + eocd + 16);
    for (k = 0; k < n; k++) {
        unsigned method, nlen, elen, clen2;
        unsigned long csize, usize, loff;
        const unsigned char *fn;
        long base, j;
        int match;
        if (p < 0 || p + 46 > len || rd32(zip + p) != 0x02014b50UL) return NULL;
        method = rd16(zip + p + 10);
        csize = rd32(zip + p + 20);
        usize = rd32(zip + p + 24);
        nlen = rd16(zip + p + 28);
        elen = rd16(zip + p + 30);
        clen2 = rd16(zip + p + 32);
        loff = rd32(zip + p + 42);
        if (p + 46 + (long)nlen > len) return NULL;
        fn = zip + p + 46;
        /* the part after the last slash */
        base = 0;
        for (j = 0; j < (long)nlen; j++) if (fn[j] == '/' || fn[j] == '\\') base = j + 1;
        match = (long)strlen(name) == (long)nlen - base;
        for (j = base; match && j < (long)nlen; j++) if (lc(fn[j]) != lc((unsigned char)name[j - base])) match = 0;
        if (match && usize > 0 && usize < 16UL * 1024 * 1024 && (method == 0 || method == 8)) {
            long d;
            unsigned char *out;
            if ((long)loff + 30 > len || rd32(zip + loff) != 0x04034b50UL) return NULL;
            d = (long)loff + 30 + rd16(zip + loff + 26) + rd16(zip + loff + 28);
            if (d < 0 || d > len || (unsigned long)(len - d) < csize) return NULL;
            out = malloc(usize);
            if (!out) return NULL;
            if (method == 0) {
                if (csize != usize) { free(out); return NULL; }
                memcpy(out, zip + d, usize);
            } else if (aw_inflate(out, usize, zip + d, csize) != (long)usize) { free(out); return NULL; }
            *outlen = (long)usize;
            return out;
        }
        p += 46 + nlen + elen + clen2;
    }
    return NULL;
}

/* ---- BMP ---------------------------------------------------------- */

int skin_bmp(struct SkinImg *im, const unsigned char *d, long len)
{
    unsigned long off, hs, comp = 0, ncol;
    long w, h, x, y, stride;
    int bpp, topdown = 0, pe = 4;
    uint32_t pal[256];
    uint32_t mask[3] = { 0x7c00, 0x03e0, 0x001f };
    const unsigned char *pp;
    im->px = NULL; im->w = im->h = 0;
    if (len < 26 || d[0] != 'B' || d[1] != 'M') return 0;
    off = rd32(d + 10);
    hs = rd32(d + 14);
    if (hs == 12) {
        w = rd16(d + 18); h = (short)rd16(d + 20); bpp = rd16(d + 24); pe = 3;
    } else {
        if (hs < 40 || len < 54) return 0;
        w = (long)rd32(d + 18); h = (long)rd32(d + 22); bpp = rd16(d + 28); comp = rd32(d + 30);
    }
    if (h < 0) { h = -h; topdown = 1; }
    if (w <= 0 || h <= 0 || w > 4096 || h > 4096) return 0;
    if (bpp != 1 && bpp != 4 && bpp != 8 && bpp != 16 && bpp != 24 && bpp != 32) return 0;
    if (comp != 0 && comp != 1 && comp != 2 && comp != 3) return 0;
    if (comp == 3) {
        if (14 + 40 + 12 <= len && hs == 40) { mask[0] = rd32(d + 54); mask[1] = rd32(d + 58); mask[2] = rd32(d + 62); }
        else if (hs >= 52 && 14 + 52 <= len) { mask[0] = rd32(d + 54); mask[1] = rd32(d + 58); mask[2] = rd32(d + 62); }
    } else if (bpp == 32) { mask[0] = 0xff0000; mask[1] = 0xff00; mask[2] = 0xff; }
    memset(pal, 0, sizeof(pal));
    if (bpp <= 8) {
        unsigned long i;
        ncol = hs == 12 ? (1UL << bpp) : rd32(d + 46);
        if (!ncol || ncol > (1UL << bpp)) ncol = 1UL << bpp;
        pp = d + 14 + hs;
        for (i = 0; i < ncol; i++) {
            if (pp + 3 > d + len) break;
            pal[i] = 0xff000000UL | ((uint32_t)pp[2] << 16) | ((uint32_t)pp[1] << 8) | pp[0];
            pp += pe;
        }
    }
    if (off >= (unsigned long)len) return 0;
    im->px = malloc((size_t)w * h * 4);
    if (!im->px) return 0;
    im->w = (int)w; im->h = (int)h;
    for (x = 0; x < w * h; x++) im->px[x] = pal[0] ? pal[0] : 0xff000000UL;

    if (comp == 1 || comp == 2) {           /* RLE8 / RLE4 */
        const unsigned char *s = d + off, *e = d + len;
        long cx = 0, cy = 0;
#define PUT(v) do { if (cx < w && cy < h) im->px[(topdown ? cy : h - 1 - cy) * w + cx] = pal[(v) & 255]; cx++; } while (0)
        while (s + 1 < e && cy < h) {
            int n = s[0], c = s[1];
            s += 2;
            if (n) {
                int i;
                for (i = 0; i < n; i++) {
                    if (comp == 1) PUT(c); else PUT(i & 1 ? c & 15 : c >> 4);
                }
            } else if (c == 0) { cx = 0; cy++; }
            else if (c == 1) break;
            else if (c == 2) { if (s + 1 >= e) break; cx += s[0]; cy += s[1]; s += 2; }
            else {
                int i, bytes = comp == 1 ? c : (c + 1) / 2;
                if (s + bytes > e) break;
                for (i = 0; i < c; i++) {
                    if (comp == 1) PUT(s[i]); else PUT(i & 1 ? s[i / 2] & 15 : s[i / 2] >> 4);
                }
                s += (bytes + 1) & ~1;
            }
        }
#undef PUT
        return 1;
    }

    stride = ((w * bpp + 31) / 32) * 4;
    for (y = 0; y < h; y++) {
        const unsigned char *r = d + off + (topdown ? y : h - 1 - y) * stride;
        uint32_t *o = im->px + y * w;
        if (r + stride > d + len) {
            if (r + (w * bpp + 7) / 8 > d + len) continue;
        }
        switch (bpp) {
        case 1: for (x = 0; x < w; x++) o[x] = pal[(r[x >> 3] >> (7 - (x & 7))) & 1]; break;
        case 4: for (x = 0; x < w; x++) o[x] = pal[(x & 1) ? r[x >> 1] & 15 : r[x >> 1] >> 4]; break;
        case 8: for (x = 0; x < w; x++) o[x] = pal[r[x]]; break;
        case 24: for (x = 0; x < w; x++) o[x] = 0xff000000UL | ((uint32_t)r[x * 3 + 2] << 16) | ((uint32_t)r[x * 3 + 1] << 8) | r[x * 3]; break;
        case 16: case 32:
            for (x = 0; x < w; x++) {
                uint32_t v = bpp == 16 ? rd16(r + x * 2) : (uint32_t)rd32(r + x * 4), c = 0xff000000UL;
                int ch;
                for (ch = 0; ch < 3; ch++) {
                    uint32_t m = mask[ch], q;
                    int sh = 0, bits = 0;
                    if (!m) continue;
                    while (!((m >> sh) & 1)) sh++;
                    while (((m >> (sh + bits)) & 1) && bits < 32) bits++;
                    q = (v & m) >> sh;
                    q = bits >= 8 ? q >> (bits - 8) : (q * 255) / ((1u << bits) - 1);
                    c |= q << (16 - ch * 8);
                }
                o[x] = c;
            }
            break;
        }
    }
    return 1;
}

/* ---- the text files ------------------------------------------------ */

static uint32_t rgb3(int r, int g, int b)
{
    if (r < 0) r = 0; if (r > 255) r = 255;
    if (g < 0) g = 0; if (g > 255) g = 255;
    if (b < 0) b = 0; if (b > 255) b = 255;
    return 0xff000000UL | ((uint32_t)r << 16) | ((uint32_t)g << 8) | (uint32_t)b;
}

static void parse_viscolor(struct Skin *s, const unsigned char *t, long len)
{
    long i = 0;
    int line = 0;
    while (i < len && line < 24) {
        int v[3], n = 0;
        while (i < len && t[i] != '\n' && n < 3) {
            if (t[i] >= '0' && t[i] <= '9') {
                int a = 0;
                while (i < len && t[i] >= '0' && t[i] <= '9') a = a * 10 + (t[i++] - '0');
                v[n++] = a;
            } else if (t[i] == '/' && i + 1 < len && t[i + 1] == '/') {
                while (i < len && t[i] != '\n') i++;
            } else i++;
        }
        while (i < len && t[i] != '\n') i++;
        i++;
        if (n == 3) s->vis[line++] = rgb3(v[0], v[1], v[2]);
    }
}

static int hexv(int c) { return c >= '0' && c <= '9' ? c - '0' : (c = lc(c)) >= 'a' && c <= 'f' ? c - 'a' + 10 : -1; }

static void parse_pledit(struct Skin *s, const unsigned char *t, long len)
{
    long i = 0;
    while (i < len) {
        char key[24];
        int k = 0;
        long e;
        while (i < len && (t[i] == ' ' || t[i] == '\t' || t[i] == '\r' || t[i] == '\n')) i++;
        while (i < len && t[i] != '=' && t[i] != '\n' && k < 23) key[k++] = (char)lc(t[i++]);
        while (k && key[k - 1] == ' ') k--;
        key[k] = 0;
        if (i < len && t[i] == '=') {
            i++;
            while (i < len && (t[i] == ' ' || t[i] == '\t')) i++;
            e = i;
            while (e < len && t[e] != '\n' && t[e] != '\r') e++;
            if (strcmp(key, "font") == 0) {
                long n = e - i;
                if (n > (long)sizeof(s->pl_font) - 1) n = sizeof(s->pl_font) - 1;
                memcpy(s->pl_font, t + i, n);
                s->pl_font[n] = 0;
            } else {
                long j = i;
                uint32_t c = 0;
                int nd = 0;
                if (j < e && t[j] == '#') j++;
                while (j < e && nd < 6 && hexv(t[j]) >= 0) { c = (c << 4) | hexv(t[j]); j++; nd++; }
                if (nd == 6) {
                    c |= 0xff000000UL;
                    if (strcmp(key, "normal") == 0) s->pl_normal = c;
                    else if (strcmp(key, "current") == 0) s->pl_current = c;
                    else if (strcmp(key, "normalbg") == 0) s->pl_normalbg = c;
                    else if (strcmp(key, "selectedbg") == 0) s->pl_selectbg = c;
                }
            }
            i = e;
        } else
            while (i < len && t[i] != '\n') i++;
    }
}

/* ---- putting it together ------------------------------------------ */

typedef unsigned char *(*getfn)(void *ctx, const char *name, long *len);

struct zipctx { const unsigned char *zip; long len; };
static unsigned char *zget(void *ctx, const char *name, long *len)
{
    struct zipctx *z = ctx;
    return skin_zip_get(z->zip, z->len, name, len);
}

static void copy_img(struct SkinImg *d, const struct SkinImg *s)
{
    d->px = NULL; d->w = d->h = 0;
    if (!s || !s->px) return;
    d->px = malloc((size_t)s->w * s->h * 4);
    if (!d->px) return;
    memcpy(d->px, s->px, (size_t)s->w * s->h * 4);
    d->w = s->w; d->h = s->h;
}

static int load(struct Skin *s, getfn get, void *ctx, const struct Skin *base)
{
    int i;
    long len;
    unsigned char *f;
    memset(s, 0, sizeof(*s));
    for (i = 0; i < 24; i++) s->vis[i] = base ? base->vis[i] : rgb3(def_vis[i][0], def_vis[i][1], def_vis[i][2]);
    s->pl_normal = base ? base->pl_normal : 0xff00ff00UL;
    s->pl_current = base ? base->pl_current : 0xffffffffUL;
    s->pl_normalbg = base ? base->pl_normalbg : 0xff000000UL;
    s->pl_selectbg = base ? base->pl_selectbg : 0xff0000ffUL;

    for (i = 0; i < SKS_N; i++) {
        const char *fn = sheet_file[i];
        f = NULL;
        if (i == SKS_NUMBERS) {
            f = get(ctx, "nums_ex.bmp", &len);
            if (f) s->nums_ex = 1;
        }
        if (!f) f = get(ctx, fn, &len);
        if (f) {
            if (skin_bmp(&s->sh[i], f, len)) s->loaded++;
            free(f);
        }
        if (!s->sh[i].px) {
            if (i == SKS_BALANCE && s->sh[SKS_VOLUME].px) copy_img(&s->sh[i], &s->sh[SKS_VOLUME]);   /* as Winamp does */
            else if (base) {
                copy_img(&s->sh[i], &base->sh[i]);
                if (i == SKS_NUMBERS) s->nums_ex = base->nums_ex;
            }
        }
    }
    if (!s->sh[SKS_MAIN].px) { skin_free(s); return 0; }
    f = get(ctx, "viscolor.txt", &len);
    if (f) { parse_viscolor(s, f, len); free(f); }
    f = get(ctx, "pledit.txt", &len);
    if (f) { parse_pledit(s, f, len); free(f); }
    return 1;
}

int skin_load_zip(struct Skin *s, const unsigned char *zip, long len, const struct Skin *base)
{
    struct zipctx z;
    z.zip = zip; z.len = len;
    return load(s, zget, &z, base);
}

int skin_load_dir(struct Skin *s, skin_readfn rd, void *ctx, const struct Skin *base)
{
    return load(s, rd, ctx, base);
}

void skin_free(struct Skin *s)
{
    int i;
    for (i = 0; i < SKS_N; i++) { free(s->sh[i].px); s->sh[i].px = NULL; }
}
