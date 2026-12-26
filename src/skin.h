/*
 * AmiWave - Winamp 2.x ("classic") skins: the loader
 *
 * A skin is a .wsz file (a ZIP archive) or a drawer of BMP pictures and a
 * few text files. Portable C: the caller gives either the whole archive
 * in memory or a function that reads one file of the drawer.
 */
#ifndef AW_SKIN_H
#define AW_SKIN_H

#include <stdint.h>

enum {
    SKS_MAIN, SKS_TITLEBAR, SKS_CBUTTONS, SKS_SHUFREP, SKS_POSBAR, SKS_VOLUME,
    SKS_BALANCE, SKS_MONOSTER, SKS_PLAYPAUS, SKS_NUMBERS, SKS_TEXT,
    SKS_EQMAIN, SKS_EQEX, SKS_PLEDIT, SKS_N
};

struct SkinImg { uint32_t *px; int w, h; };    /* 0xFFRRGGBB, stride w */

struct Skin {
    struct SkinImg sh[SKS_N];
    int nums_ex;                /* the numbers came from nums_ex.bmp (11 glyphs, minus sign) */
    uint32_t vis[24];           /* viscolor.txt: 0 background, 1 dots, 2..17 bars top..bottom,
                                   18..22 the scope, 23 the peaks */
    uint32_t pl_normal, pl_current, pl_normalbg, pl_selectbg;
    char pl_font[48];
    int loaded;                 /* how many of the pictures the skin had itself */
};

/* reads one file of an unpacked skin drawer by its name (any case);
   returns a malloc()ed buffer (the caller frees it) or NULL */
typedef unsigned char *(*skin_readfn)(void *ctx, const char *name, long *len);

/* fill a skin; base (may be NULL) gives what the skin leaves out.
   Return 0 when it isn't a usable skin (no main.bmp) */
int  skin_load_zip(struct Skin *s, const unsigned char *zip, long len, const struct Skin *base);
int  skin_load_dir(struct Skin *s, skin_readfn rd, void *ctx, const struct Skin *base);
void skin_free(struct Skin *s);

/* exposed for the tests */
int  skin_bmp(struct SkinImg *im, const unsigned char *d, long len);
unsigned char *skin_zip_get(const unsigned char *zip, long len, const char *name, long *outlen);

#endif
