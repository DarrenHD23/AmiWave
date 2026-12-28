/*
 * AmiWave - the main window drawn with a Winamp 2.x skin.
 *
 * The window is composed at the skin's own size (275 pixels wide) in
 * w->fb. Each part (the time, the visualiser, a slider ...) is drawn again
 * only when what it shows changes, and the parts drawn are then copied to
 * the window's buffer, doubled at 2x. The playlist's names are drawn
 * straight at the window's size, so they stay sharp at 2x.
 *
 * Where everything goes follows the layout of Winamp 2.9 (as documented
 * by the Webamp project and the skin guides).
 */
#include <stdlib.h>
#include <string.h>
#include "skinwin.h"
#include "rgbgfx.h"
#include "fontdata.h"

/* ---- drawing at skin size ---------------------------------------- */

static uint32_t *FB;
static int FBW = SKW_W, FBH;

static void spr(const struct Skin *sk, int sh, int sx, int sy, int w, int h, int dx, int dy)
{
    const struct SkinImg *im = &sk->sh[sh];
    int y;
    if (!im->px) return;
    if (sx < 0) { w += sx; dx -= sx; sx = 0; }
    if (sy < 0) { h += sy; dy -= sy; sy = 0; }
    if (sx + w > im->w) w = im->w - sx;
    if (sy + h > im->h) h = im->h - sy;
    if (dx < 0) { w += dx; sx -= dx; dx = 0; }
    if (dy < 0) { h += dy; sy -= dy; dy = 0; }
    if (dx + w > FBW) w = FBW - dx;
    if (dy + h > FBH) h = FBH - dy;
    if (w <= 0 || h <= 0) return;
    for (y = 0; y < h; y++)
        memcpy(FB + (dy + y) * FBW + dx, im->px + (sy + y) * im->w + sx, (size_t)w * 4);
}

static void fill(int x, int y, int w, int h, uint32_t c)
{
    int i, j;
    if (x < 0) { w += x; x = 0; }
    if (y < 0) { h += y; y = 0; }
    if (x + w > FBW) w = FBW - x;
    if (y + h > FBH) h = FBH - y;
    for (j = 0; j < h; j++) for (i = 0; i < w; i++) FB[(y + j) * FBW + x + i] = c;
}

static void pset(int x, int y, uint32_t c)
{
    if (x >= 0 && y >= 0 && x < FBW && y < FBH) FB[y * FBW + x] = c;
}

static uint32_t spix(const struct Skin *sk, int sh, int x, int y, uint32_t def)
{
    const struct SkinImg *im = &sk->sh[sh];
    if (!im->px || x < 0 || y < 0 || x >= im->w || y >= im->h) return def;
    return im->px[y * im->w + x];
}

/* ---- the skin's 5x6 font (text.bmp) ------------------------------ */

static void glyph_pos(unsigned char c, int *row, int *col)
{
    static const char r1[] = "0123456789\x01.:()-'!_+\\/[]^&%,=$#";
    const char *p;
    *row = 0; *col = 30;
    if (c >= 'A' && c <= 'Z') c += 32;
    if (c >= 0xc0) {                /* Latin-1 letters without their accents */
        static const char base[] = "aaaaaaaceeeeiiiidnooooo*ouuuuyps" "aaaaaaaceeeeiiiidnooooo/ouuuuypy";
        if (c == 0xc5 || c == 0xe5) { *row = 2; *col = 0; return; }
        if (c == 0xd6 || c == 0xf6) { *row = 2; *col = 1; return; }
        if (c == 0xc4 || c == 0xe4) { *row = 2; *col = 2; return; }
        c = (unsigned char)base[c - 0xc0];
        if (c >= 'A' && c <= 'Z') c += 32;
    }
    if (c >= 'a' && c <= 'z') { *col = c - 'a'; return; }
    if (c == '"') { *col = 26; return; }
    if (c == '@') { *col = 27; return; }
    if (c == ' ') return;
    if (c == '?') { *row = 2; *col = 3; return; }
    if (c == '*') { *row = 2; *col = 4; return; }
    if (c == '<' || c == '{') c = '[';
    if (c == '>' || c == '}') c = ']';
    if (c == '`') c = '\'';
    if (c == '|') c = '!';
    if (c == '~') c = '-';
    if (c == ';') c = ':';
    for (p = r1; *p; p++) if ((unsigned char)*p == c) { *row = 1; *col = (int)(p - r1); return; }
}

/* draws s at x, y, clipped to cx0..cx1-1 */
static void stext(const struct Skin *sk, int x, int y, const char *s, int cx0, int cx1)
{
    for (; *s; s++, x += 5) {
        int row, col, i, j;
        if (x + 5 <= cx0) continue;
        if (x >= cx1) break;
        glyph_pos((unsigned char)*s, &row, &col);
        for (j = 0; j < 6; j++)
            for (i = 0; i < 5; i++)
                if (x + i >= cx0 && x + i < cx1)
                    pset(x + i, y + j, spix(sk, SKS_TEXT, col * 5 + i, row * 6 + j, sk->pl_normalbg));
    }
}

/* ---- the parts ---------------------------------------------------- */

static unsigned long mix(unsigned long h, unsigned long v) { return (h ^ v) * 16777619UL + 0x9e37UL; }
static unsigned long strhash(unsigned long h, const char *s) { if (s) while (*s) h = mix(h, (unsigned char)*s++); return h; }

enum { P_TITLE, P_IND, P_TIME, P_VIS, P_MARQ, P_INFO, P_MONO, P_VOL, P_BAL, P_WINS, P_POS, P_CBUT, P_EJECT, P_SHREP,
       P_EQTITLE, P_EQBTN, P_EQPRESET, P_EQGRAPH, P_EQSLID,
       P_PLTOP, P_PLLIST, P_PLSCROLL, P_PLBOTTOM, P_STATUS, P_N };

static unsigned long last_key[P_N];

static int eqy(const struct SkinState *st) { (void)st; return SKW_MAINH; }
static int ply(const struct SkinState *st) { return SKW_MAINH + (st->show_eq ? SKW_EQH : 0); }

#define PR(id) (w->pressed == (id))

static void fmt_time(char *b, long t)
{
    /* m:ss, or h:mm:ss */
    char tmp[16];
    int n = 0, i = 0;
    if (t < 0) t = 0;
    if (t >= 3600) {
        long h = t / 3600;
        do tmp[n++] = (char)('0' + h % 10); while ((h /= 10) && n < 6);
        while (n) b[i++] = tmp[--n];
        b[i++] = ':';
        b[i++] = (char)('0' + (t / 600) % 6);
        b[i++] = (char)('0' + (t / 60) % 10);
    } else {
        long m = t / 60;
        do tmp[n++] = (char)('0' + m % 10); while ((m /= 10) && n < 6);
        while (n) b[i++] = tmp[--n];
    }
    b[i++] = ':';
    b[i++] = (char)('0' + (t % 60) / 10);
    b[i++] = (char)('0' + t % 10);
    b[i] = 0;
}

/* each part: its rectangle (skin pixels, -1 h: not shown), a key of what
   it shows, and how to draw it */
static void part_rect(const struct SkinWin *w, const struct SkinState *st, int p, int *x, int *y, int *pw, int *ph)
{
    int e = eqy(st), l = ply(st);
    static const short r[P_N][4] = {
        {0,0,275,14},{24,28,11,9},{36,26,63,13},{24,43,76,16},{111,27,154,6},{111,43,56,6},{212,41,56,12},
        {107,57,68,13},{177,57,38,13},{219,58,46,12},{16,72,248,10},{16,88,115,18},{136,89,22,16},{164,89,74,15},
        {0,0,275,14},{14,18,58,12},{217,18,44,12},{86,17,113,19},{21,38,234,64},
        {0,0,275,20},{12,20,243,0},{255,20,20,0},{0,0,275,38},{0,0,275,SKW_STH}
    };
    (void)w;
    *x = r[p][0]; *y = r[p][1]; *pw = r[p][2]; *ph = r[p][3];
    if (p >= P_EQTITLE && p <= P_EQSLID) { if (!st->show_eq) *ph = -1; else *y += e; }
    if (p == P_STATUS) { *y = l + (st->show_pl ? SKW_PLH : 0); return; }
    if (p >= P_PLTOP) {
        if (!st->show_pl) { *ph = -1; return; }
        if (p == P_PLLIST || p == P_PLSCROLL) *ph = SKW_PLH - 58;
        if (p == P_PLBOTTOM) *y = SKW_PLH - 38;
        *y += l;
    }
}

static int pl_rows(void) { return (SKW_PLH - 58) / 13; }

static unsigned long part_key(const struct SkinWin *w, const struct SkinState *st, int p)
{
    unsigned long h = 0x811c9dc5UL + (unsigned long)p;
    int i;
    switch (p) {
    case P_TITLE: h = mix(h, st->active); for (i = SKH_OPTIONS; i <= SKH_CLOSE; i++) h = mix(h, PR(i)); break;
    case P_IND: h = mix(h, st->state); break;
    case P_TIME:
        h = mix(h, st->state); h = mix(h, st->blink); h = mix(h, st->remaining);
        h = mix(h, (unsigned long)st->elapsed); h = mix(h, (unsigned long)st->total);
        break;
    case P_VIS:
        h = mix(h, st->vis_mode);
        if (st->vis_mode >= SKV_STYLE) h = mix(h, st->vis_frame);
        else if (st->vis_mode == 0) {
            for (i = 0; i < 19; i++) { h = mix(h, st->bars ? st->bars[i] : 0); h = mix(h, st->peaks ? st->peaks[i] : 0); }
        } else if (st->vis_mode == 1)
            for (i = 0; i < 76; i++) h = mix(h, st->scope ? st->scope[i] + 9 : 0);
        break;
    case P_MARQ: h = strhash(h, st->title); h = mix(h, (unsigned long)w->mq_off); break;
    case P_INFO: h = mix(h, st->state != 0); h = mix(h, st->kbps); h = mix(h, st->khz); break;
    case P_MONO: h = mix(h, st->state ? st->stereo + 2 : 0); break;
    case P_VOL: h = mix(h, st->volume); h = mix(h, PR(SKH_VOLUME)); break;
    case P_BAL: h = mix(h, st->balance + 200); h = mix(h, PR(SKH_BALANCE)); break;
    case P_WINS: h = mix(h, st->show_eq); h = mix(h, st->show_pl); h = mix(h, PR(SKH_EQBTN)); h = mix(h, PR(SKH_PLBTN)); break;
    case P_POS: h = mix(h, (unsigned long)(st->pos + 2)); h = mix(h, PR(SKH_POS)); break;
    case P_CBUT: for (i = SKH_PREV; i <= SKH_NEXT; i++) h = mix(h, PR(i)); break;
    case P_EJECT: h = mix(h, PR(SKH_EJECT)); break;
    case P_SHREP: h = mix(h, st->shuffle); h = mix(h, st->repeat); h = mix(h, PR(SKH_SHUFFLE)); h = mix(h, PR(SKH_REPEAT)); break;
    case P_EQTITLE: h = mix(h, st->active); h = mix(h, PR(SKH_EQ_CLOSE)); break;
    case P_EQBTN: h = mix(h, st->eq_on); h = mix(h, st->eq_auto); h = mix(h, PR(SKH_EQ_ON)); h = mix(h, PR(SKH_EQ_AUTO)); break;
    case P_EQPRESET: h = mix(h, PR(SKH_EQ_PRESETS)); break;
    case P_EQGRAPH: case P_EQSLID:
        h = mix(h, st->pre + 20); for (i = 0; i < 10; i++) h = mix(h, st->eq[i] + 20);
        if (p == P_EQSLID) h = mix(h, (unsigned long)w->pressed);
        break;
    case P_PLTOP: h = mix(h, st->active); h = mix(h, PR(SKH_PL_CLOSE)); break;
    case P_PLLIST: case P_PLSCROLL: {
        int n = pl_rows();
        h = mix(h, (unsigned long)st->pl_count); h = mix(h, (unsigned long)st->pl_top);
        h = mix(h, (unsigned long)(st->pl_cur + 1)); h = mix(h, (unsigned long)(st->pl_sel + 1));
        if (p == P_PLSCROLL) { h = mix(h, PR(SKH_PL_SCROLL)); break; }
        for (i = st->pl_top; i < st->pl_top + n && i < st->pl_count; i++) {
            if (st->pl_name) h = strhash(h, st->pl_name(st->pl_ctx, i));
            if (st->pl_len) h = mix(h, (unsigned long)st->pl_len(st->pl_ctx, i));
        }
        break;
    }
    case P_STATUS: h = strhash(h, st->status); break;
    case P_PLBOTTOM:
        h = mix(h, (unsigned long)st->pl_total); h = mix(h, st->state);
        h = mix(h, (unsigned long)st->elapsed); h = mix(h, st->remaining); h = mix(h, (unsigned long)st->total);
        for (i = SKH_PL_ADD; i <= SKH_PL_EJECT; i++) h = mix(h, PR(i));
        break;
    }
    return h;
}

static void draw_vis(const struct Skin *sk, const struct SkinState *st)
{
    int x, y, i;
    const int X = 24, Y = 43;
    if (st->vis_mode >= SKV_STYLE) {      /* drawn later, at the window's size */
        fill(X, Y, 76, 16, sk->vis[0]);
        return;
    }
    for (y = 0; y < 16; y++)
        for (x = 0; x < 76; x++)
            pset(X + x, Y + y, ((x & 1) && (y & 1)) ? sk->vis[1] : sk->vis[0]);
    if (st->vis_mode == 0 && st->bars) {
        for (i = 0; i < 19; i++) {
            int hgt = st->bars[i];
            if (hgt > 16) hgt = 16;
            for (y = 16 - hgt; y < 16; y++)
                for (x = 0; x < 3; x++) pset(X + i * 4 + x, Y + y, sk->vis[2 + y]);
            if (st->peaks && st->peaks[i] > 0) {
                int py = 16 - (st->peaks[i] > 16 ? 16 : st->peaks[i]);
                for (x = 0; x < 3; x++) pset(X + i * 4 + x, Y + py, sk->vis[23]);
            }
        }
    } else if (st->vis_mode == 1 && st->scope) {
        int py = -1;
        for (x = 0; x < 76; x++) {
            int v = st->scope[x], yy, a, b, c;
            if (v < -8) v = -8;
            if (v > 7) v = 7;
            yy = 8 - v - 1;
            if (yy < 0) yy = 0;
            if (yy > 15) yy = 15;
            a = py < 0 ? yy : py; b = yy;
            if (a > b) { c = a; a = b; b = c; }
            for (c = a; c <= b; c++) {
                int d = c - 8 < 0 ? 8 - c : c - 8;     /* the further out, the next colour */
                pset(X + x, Y + c, sk->vis[18 + (d > 8 ? 4 : d / 2)]);
            }
            py = yy;
        }
    }
}

static void draw_eq_slider(const struct Skin *sk, int x, int y, int v, int sel)
{
    int n, ty;
    if (v < -12) v = -12;
    if (v > 12) v = 12;
    /* 28 pictures of the slot, 14 to a row; the first one goes with the
       thumb at the top */
    n = ((12 - v) * 27 + 12) / 24;
    spr(sk, SKS_EQMAIN, 13 + (n % 14) * 15, 164 + (n / 14) * 65, 14, 63, x, y);
    ty = (12 - v) * 51 / 24;
    spr(sk, SKS_EQMAIN, 0, sel ? 176 : 164, 11, 11, x + 1, y + ty);
}

static void draw_part(struct SkinWin *w, const struct SkinState *st, int p)
{
    const struct Skin *sk = w->skin;
    int x, y, pw, ph, e = eqy(st), l = ply(st), i;
    char b[32];
    part_rect(w, st, p, &x, &y, &pw, &ph);
    if (ph < 0) return;
    if (p < P_EQTITLE) spr(sk, SKS_MAIN, x, y, pw, ph, x, y);
    else if (p < P_PLTOP) spr(sk, SKS_EQMAIN, x, y - e, pw, ph, x, y);

    switch (p) {
    case P_TITLE:
        spr(sk, SKS_TITLEBAR, 27, st->active ? 0 : 15, 275, 14, 0, 0);
        if (PR(SKH_OPTIONS)) spr(sk, SKS_TITLEBAR, 0, 9, 9, 9, 6, 3);
        if (PR(SKH_MINIMIZE)) spr(sk, SKS_TITLEBAR, 9, 9, 9, 9, 244, 3);
        if (PR(SKH_SHADE)) spr(sk, SKS_TITLEBAR, 9, 18, 9, 9, 254, 3);
        if (PR(SKH_CLOSE)) spr(sk, SKS_TITLEBAR, 18, 9, 9, 9, 264, 3);
        break;
    case P_IND:
        if (st->state == 1) {
            spr(sk, SKS_PLAYPAUS, 0, 0, 9, 9, 26, 28);
            spr(sk, SKS_PLAYPAUS, 39, 0, 3, 9, 24, 28);
        } else
            spr(sk, SKS_PLAYPAUS, st->state == 2 ? 9 : 18, 0, 9, 9, 26, 28);
        break;
    case P_TIME:
        if (st->state && st->blink) {
            long t = st->remaining && st->total ? st->total - st->elapsed : st->elapsed;
            long m, s;
            static const short dx[4] = { 48, 60, 78, 90 };
            int d[4];
            if (t < 0) t = 0;
            m = t / 60; s = t % 60;
            if (m > 99) m %= 100;
            d[0] = (int)(m / 10); d[1] = (int)(m % 10); d[2] = (int)(s / 10); d[3] = (int)(s % 10);
            for (i = 0; i < 4; i++) spr(sk, SKS_NUMBERS, d[i] * 9, 0, 9, 13, dx[i], 26);
            if (st->remaining && st->total) {
                if (sk->nums_ex) spr(sk, SKS_NUMBERS, 99, 0, 9, 13, 36, 26);
                else spr(sk, SKS_NUMBERS, 20, 6, 5, 1, 40, 32);
            }
        }
        break;
    case P_VIS: draw_vis(sk, st); break;
    case P_MARQ: {
        const char *t = st->title ? st->title : "";
        int tw = (int)strlen(t) * 5;
        if (tw <= 154) stext(sk, 111, 27, t, 111, 265);
        else {
            /* round and round: the title, a gap, the title again */
            static const char gap[] = "  ***  ";
            int cyc = tw + (int)(sizeof(gap) - 1) * 5, o = w->mq_off % cyc;
            stext(sk, 111 - o, 27, t, 111, 265);
            stext(sk, 111 - o + tw, 27, gap, 111, 265);
            stext(sk, 111 - o + cyc, 27, t, 111, 265);
        }
        break;
    }
    case P_INFO:
        if (st->state) {
            int k = st->kbps, z = st->khz;
            b[0] = (char)(k >= 100 ? '0' + (k / 100) % 10 : ' ');
            b[1] = (char)(k >= 10 ? '0' + (k / 10) % 10 : ' ');
            b[2] = (char)('0' + k % 10);
            b[3] = 0;
            if (k > 0) stext(sk, 111, 43, b, 111, 126);
            b[0] = (char)(z >= 10 ? '0' + (z / 10) % 10 : ' ');
            b[1] = (char)('0' + z % 10);
            b[2] = 0;
            if (z > 0) stext(sk, 156, 43, b, 156, 166);
        }
        break;
    case P_MONO:
        spr(sk, SKS_MONOSTER, 29, st->state && st->stereo == 0 ? 0 : 12, 27, 12, 212, 41);
        spr(sk, SKS_MONOSTER, 0, st->state && st->stereo == 1 ? 0 : 12, 29, 12, 239, 41);
        break;
    case P_VOL: {
        int v = st->volume < 0 ? 0 : st->volume > 100 ? 100 : st->volume;
        spr(sk, SKS_VOLUME, 0, ((v * 27 + 50) / 100) * 15, 68, 13, 107, 57);
        if (sk->sh[SKS_VOLUME].h >= 433) spr(sk, SKS_VOLUME, PR(SKH_VOLUME) ? 0 : 15, 422, 14, 11, 107 + (54 * v + 50) / 100, 58);
        break;
    }
    case P_BAL: {
        int v = st->balance < -100 ? -100 : st->balance > 100 ? 100 : st->balance, a = v < 0 ? -v : v;
        spr(sk, SKS_BALANCE, 9, ((a * 27 + 50) / 100) * 15, 38, 13, 177, 57);
        if (sk->sh[SKS_BALANCE].h >= 433) spr(sk, SKS_BALANCE, PR(SKH_BALANCE) ? 0 : 15, 422, 14, 11, 177 + (24 * (v + 100) + 100) / 200, 58);
        break;
    }
    case P_WINS:
        spr(sk, SKS_SHUFREP, PR(SKH_EQBTN) ? 46 : 0, st->show_eq ? 73 : 61, 23, 12, 219, 58);
        spr(sk, SKS_SHUFREP, PR(SKH_PLBTN) ? 69 : 23, st->show_pl ? 73 : 61, 23, 12, 242, 58);
        break;
    case P_POS:
        spr(sk, SKS_POSBAR, 0, 0, 248, 10, 16, 72);
        if (st->pos >= 0) {
            int v = st->pos > 1000 ? 1000 : st->pos;
            spr(sk, SKS_POSBAR, PR(SKH_POS) ? 278 : 248, 0, 29, 10, 16 + (219 * v + 500) / 1000, 72);
        }
        break;
    case P_CBUT:
        spr(sk, SKS_CBUTTONS, 0, PR(SKH_PREV) ? 18 : 0, 23, 18, 16, 88);
        spr(sk, SKS_CBUTTONS, 23, PR(SKH_PLAY) ? 18 : 0, 23, 18, 39, 88);
        spr(sk, SKS_CBUTTONS, 46, PR(SKH_PAUSE) ? 18 : 0, 23, 18, 62, 88);
        spr(sk, SKS_CBUTTONS, 69, PR(SKH_STOP) ? 18 : 0, 23, 18, 85, 88);
        spr(sk, SKS_CBUTTONS, 92, PR(SKH_NEXT) ? 18 : 0, 22, 18, 108, 88);
        break;
    case P_EJECT: spr(sk, SKS_CBUTTONS, 114, PR(SKH_EJECT) ? 16 : 0, 22, 16, 136, 89); break;
    case P_SHREP:
        spr(sk, SKS_SHUFREP, 28, (st->shuffle ? 30 : 0) + (PR(SKH_SHUFFLE) ? 15 : 0), 47, 15, 164, 89);
        spr(sk, SKS_SHUFREP, 0, (st->repeat ? 30 : 0) + (PR(SKH_REPEAT) ? 15 : 0), 28, 15, 210, 89);
        break;

    case P_EQTITLE:
        spr(sk, SKS_EQMAIN, 0, st->active ? 134 : 149, 275, 14, 0, e);
        if (PR(SKH_EQ_CLOSE)) spr(sk, SKS_EQMAIN, 0, 125, 9, 9, 264, e + 3);
        break;
    case P_EQBTN:
        spr(sk, SKS_EQMAIN, st->eq_on ? (PR(SKH_EQ_ON) ? 187 : 69) : (PR(SKH_EQ_ON) ? 128 : 10), 119, 26, 12, 14, e + 18);
        spr(sk, SKS_EQMAIN, st->eq_auto ? (PR(SKH_EQ_AUTO) ? 213 : 95) : (PR(SKH_EQ_AUTO) ? 154 : 36), 119, 32, 12, 40, e + 18);
        break;
    case P_EQPRESET: spr(sk, SKS_EQMAIN, 224, PR(SKH_EQ_PRESETS) ? 176 : 164, 44, 12, 217, e + 18); break;
    case P_EQGRAPH: {
        int gy = e + 17, py = -1, xx;
        spr(sk, SKS_EQMAIN, 0, 294, 113, 19, 86, gy);
        spr(sk, SKS_EQMAIN, 0, 314, 113, 1, 86, gy + 9 - st->pre * 9 / 12);
        for (xx = 0; xx < 113; xx++) {
            /* the bands at x = 2, 14 .. 110, straight lines between them */
            int f = xx < 2 ? 0 : xx > 110 ? 9 * 12 : xx - 2, k = f / 12, r = f % 12, v, yy, a, c;
            v = k >= 9 ? st->eq[9] * 12 : st->eq[k] * (12 - r) + st->eq[k + 1] * r;     /* dB * 12 */
            yy = 9 - (v * 9 + (v >= 0 ? 72 : -72)) / 144;
            if (yy < 0) yy = 0;
            if (yy > 18) yy = 18;
            a = py < 0 ? yy : py;
            for (c = a < yy ? a : yy; c <= (a < yy ? yy : a); c++)
                pset(86 + xx, gy + c, spix(sk, SKS_EQMAIN, 115, 294 + c, 0xffffffffUL));
            py = yy;
        }
        break;
    }
    case P_EQSLID:
        draw_eq_slider(sk, 21, e + 38, st->pre, PR(SKH_EQ_PRE));
        for (i = 0; i < 10; i++) draw_eq_slider(sk, 78 + 18 * i, e + 38, st->eq[i], PR(SKH_EQ_BAND0 + i));
        break;

    case P_PLTOP: {
        int s = st->active ? 0 : 21, xx;
        for (xx = 25; xx < 250; xx += 25) spr(sk, SKS_PLEDIT, 127, s, 25, 20, xx, l);
        spr(sk, SKS_PLEDIT, 26, s, 100, 20, 87, l);
        spr(sk, SKS_PLEDIT, 0, s, 25, 20, 0, l);
        spr(sk, SKS_PLEDIT, 153, s, 25, 20, 250, l);
        if (PR(SKH_PL_CLOSE)) spr(sk, SKS_PLEDIT, 52, 42, 9, 9, 264, l + 3);
        break;
    }
    case P_PLLIST: {
        int yy, n = pl_rows();
        for (yy = l + 20; yy < l + SKW_PLH - 38; yy += 29) spr(sk, SKS_PLEDIT, 0, 42, 12, 29, 0, yy);
        fill(12, l + 20, 243, SKW_PLH - 58, sk->pl_normalbg);
        if (st->pl_sel >= st->pl_top && st->pl_sel < st->pl_top + n && st->pl_sel < st->pl_count)
            fill(12, l + 20 + (st->pl_sel - st->pl_top) * 13, 243, 13, sk->pl_selectbg);
        break;
    }
    case P_PLSCROLL: {
        int yy, n = pl_rows(), track = SKW_PLH - 58 - 18, top = 0;
        for (yy = l + 20; yy < l + SKW_PLH - 38; yy += 29) {
            int hh = l + SKW_PLH - 38 - yy;
            spr(sk, SKS_PLEDIT, 31, 42, 20, hh < 29 ? hh : 29, 255, yy);
        }
        if (st->pl_count > n) top = track * st->pl_top / (st->pl_count - n);
        if (top > track) top = track;
        spr(sk, SKS_PLEDIT, PR(SKH_PL_SCROLL) ? 61 : 52, 53, 8, 18, 260, l + 20 + top);
        break;
    }
    case P_STATUS: {
        /* our own strip: the main window's lower edge, stretched, with a
           display in the skin's colours and font for the decoder figures */
        int r, sy = y;
        uint32_t bg = spix(sk, SKS_TEXT, 152, 2, sk->pl_normalbg), ed;
        ed = ((bg >> 1) & 0x7f7f7f) | 0xff000000UL;
        for (r = 0; r < SKW_STH - 1; r++) spr(sk, SKS_MAIN, 0, 108, 275, 1, 0, sy + r);
        spr(sk, SKS_MAIN, 0, 115, 275, 1, 0, sy + SKW_STH - 1);
        fill(4, sy + 1, 267, 11, ed);
        fill(5, sy + 2, 265, 9, bg);
        if (st->status) stext(sk, 7, sy + 4, st->status, 7, 268);
        break;
    }
    case P_PLBOTTOM: {
        int by = l + SKW_PLH - 38;
        char t1[16], t2[16], line[40];
        spr(sk, SKS_PLEDIT, 0, 72, 125, 38, 0, by);
        spr(sk, SKS_PLEDIT, 126, 72, 150, 38, 125, by);
        /* the time of what plays / of the whole list */
        if (st->state && st->total) fmt_time(t1, st->total); else strcpy(t1, "0:00");
        if (st->pl_total >= 0) fmt_time(t2, st->pl_total); else strcpy(t2, "0:00");
        strcpy(line, t1);
        if (st->pl_total >= 0) { strcat(line, "/"); strcat(line, t2); }
        stext(sk, 125 + 7, by + 10, line, 125 + 7, 125 + 7 + 66);
        if (st->state) {
            long t = st->remaining && st->total ? st->total - st->elapsed : st->elapsed;
            fmt_time(t2, t);
            line[0] = (char)(st->remaining && st->total ? '-' : ' ');
            strcpy(line + 1, t2);
            stext(sk, 125 + 66, by + 23, line, 125 + 66, 125 + 66 + 30);
        }
        break;
    }
    }
}

/* ---- set up ------------------------------------------------------- */

int skinwin_height(int show_eq, int show_pl)
{
    return SKW_MAINH + (show_eq ? SKW_EQH : 0) + (show_pl ? SKW_PLH : 0) + SKW_STH;
}

int skinwin_pl_rows(const struct SkinWin *w) { (void)w; return pl_rows(); }

int skinwin_setup(struct SkinWin *w, const struct Skin *skin, int half, int show_eq, int show_pl)
{
    int h = skinwin_height(show_eq, show_pl);
    if (h > w->fbh || !w->fb) {
        free(w->fb);
        w->fb = malloc((size_t)SKW_W * h * 4);
        w->fbh = h;
        if (!w->fb) { w->fbh = 0; return 0; }
    }
    w->skin = skin;
    w->half = half < 2 ? 2 : half > 4 ? 4 : half;
    w->h1 = h;
    w->full = 1;
    if (!w->font || w->font_px != 9 * w->half / 2) {
        if (w->font) rf_close(w->font);
        w->font_px = 9 * w->half / 2;
        w->font = rf_open(&font_book, w->font_px);
    }
    return 1;
}

void skinwin_free(struct SkinWin *w)
{
    free(w->fb);
    w->fb = NULL;
    w->fbh = 0;
    if (w->font) rf_close(w->font);
    w->font = NULL;
}

/* ---- a frame ------------------------------------------------------ */

/* skin pixels to the window's: the start of one, and the end of a span */
#define SC(v)  ((v) * w->half / 2)
#define SCE(v) (((v) * w->half + 1) / 2)

int skinwin_smooth = 1;

#define AVG2(a, b) ((((a) ^ (b)) & 0xfefefefeUL) >> 1) + ((a) & (b))

/* one of the four pixels Scale2x makes of skin pixel (sx, sy): q 0 top left,
   1 top right, 2 bottom left, 3 bottom right. Where two neighbours meet at a
   corner Scale2x takes their colour; here it is half that, half the pixel's
   own, so the stair-steps of letters and round shapes come out soft. */
static uint32_t sub2x(const struct SkinWin *w, int sx, int sy, int q)
{
    const uint32_t *f = w->fb;
    int xl = sx > 0 ? sx - 1 : sx, xr = sx < SKW_W - 1 ? sx + 1 : sx;
    int yu = sy > 0 ? sy - 1 : sy, yd = sy < w->h1 - 1 ? sy + 1 : sy;
    uint32_t E = f[sy * SKW_W + sx], B = f[yu * SKW_W + sx], H = f[yd * SKW_W + sx];
    uint32_t D = f[sy * SKW_W + xl], F = f[sy * SKW_W + xr];
    if (B == H || D == F) return E;
    switch (q) {
    case 0: return D == B ? AVG2(D, E) : E;
    case 1: return B == F ? AVG2(F, E) : E;
    case 2: return D == H ? AVG2(D, E) : E;
    default: return H == F ? AVG2(F, E) : E;
    }
}

/* a * wa + b * wb, weights adding up to 4 */
static uint32_t mix4(uint32_t a, int wa, uint32_t b, int wb)
{
    uint32_t rb = (((a & 0xff00ffUL) * wa + (b & 0xff00ffUL) * wb) >> 2) & 0xff00ffUL;
    uint32_t g = (((a & 0x00ff00UL) * wa + (b & 0x00ff00UL) * wb) >> 2) & 0x00ff00UL;
    return rb | g;
}

static void scale_out(const struct SkinWin *w, uint32_t *dst, int dw, int dh, int x, int y, int pw, int ph)
{
    int i, j;
    if (w->half == 2) {
        for (j = 0; j < ph && y + j < dh; j++)
            memcpy(dst + (y + j) * dw + x, w->fb + (y + j) * SKW_W + x, (size_t)pw * 4);
    } else if (w->half == 4 && skinwin_smooth) {
        for (j = 0; j < ph; j++) {
            uint32_t *d0 = dst + (y + j) * 2 * dw + x * 2, *d1 = d0 + dw;
            if ((y + j) * 2 + 1 >= dh) break;
            for (i = 0; i < pw; i++) {
                d0[2 * i] = sub2x(w, x + i, y + j, 0); d0[2 * i + 1] = sub2x(w, x + i, y + j, 1);
                d1[2 * i] = sub2x(w, x + i, y + j, 2); d1[2 * i + 1] = sub2x(w, x + i, y + j, 3);
            }
        }
    } else if (w->half == 4) {
        for (j = 0; j < ph; j++) {
            const uint32_t *src = w->fb + (y + j) * SKW_W + x;
            uint32_t *d0 = dst + (y + j) * 2 * dw + x * 2, *d1 = d0 + dw;
            if ((y + j) * 2 + 1 >= dh) break;
            for (i = 0; i < pw; i++) { uint32_t c = src[i]; d0[2 * i] = d0[2 * i + 1] = c; }
            memcpy(d1, d0, (size_t)pw * 8);
        }
    } else {
        int dx0 = SC(x), dx1 = SCE(x + pw), dy0 = SC(y), dy1 = SCE(y + ph), dx, dy;
        if (dx1 > dw) dx1 = dw;
        if (dy1 > dh) dy1 = dh;
        if (!skinwin_smooth) {
            /* 1.5x: every other skin pixel twice (nearest neighbour) */
            for (dy = dy0; dy < dy1; dy++) {
                const uint32_t *src = w->fb + (dy * 2 / w->half) * SKW_W;
                uint32_t *d = dst + dy * dw;
                for (dx = dx0; dx < dx1; dx++) d[dx] = src[dx * 2 / w->half];
            }
            return;
        }
        /* 1.5x smooth: the 2x picture above shrunk by 3/4 - each 2x2 block of
           skin pixels (4x4 at 2x) gives 3x3, every one a blend of at most
           2x2 of the 2x pixels (weights 3:1, 2:2, 1:3) */
        for (dy = dy0; dy < dy1; dy++) {
            int by = dy / 3, iy = dy % 3, ka = iy, wa = 3 - iy;   /* rows ka, ka+1 of the 4 */
            uint32_t *d = dst + dy * dw;
            if (iy == 1) wa = 2;
            for (dx = dx0; dx < dx1; dx++) {
                int bx = dx / 3, ix = dx % 3, kb = ix, wb = ix == 1 ? 2 : 3 - ix;
                uint32_t p[2][2];
                int r, c;
                for (r = 0; r < 2; r++)
                    for (c = 0; c < 2; c++) {
                        int gy = ka + r, gx = kb + c;          /* 0..3 in the block's 4x4 */
                        int sx = bx * 2 + gx / 2, sy = by * 2 + gy / 2;
                        if (sx >= SKW_W) sx = SKW_W - 1;
                        if (sy >= w->h1) sy = w->h1 - 1;
                        p[r][c] = sub2x(w, sx, sy, (gy & 1) * 2 + (gx & 1));
                    }
                d[dx] = mix4(mix4(p[0][0], wb, p[0][1], 4 - wb), wa, mix4(p[1][0], wb, p[1][1], 4 - wb), 4 - wa);
            }
        }
    }
}

/* AmiWave's own visualiser styles in the skin's display, drawn at the
   window's size with the skin's visualiser colours */
static void vc_rect(void *c, int x0, int y0, int x1, int y1, uint32_t col, int a) { rg_rrect(c, x0, y0, x1, y1, 0, col, a); }
static void vc_rrect(void *c, int x0, int y0, int x1, int y1, int r, uint32_t col, int a) { rg_rrect(c, x0, y0, x1, y1, r, col, a); }
static void vc_disc(void *c, int x, int y, int r, uint32_t col, int a) { rg_disc(c, x, y, r, col, a); }
static void vc_ring(void *c, int x, int y, int r, int t, uint32_t col, int a) { rg_ring(c, x, y, r, t, col, a); }
static void vc_line(void *c, int x0, int y0, int x1, int y1, int t, uint32_t col, int a)
{
    rg_capsule(c, x0, y0, x1, y1, t / 2 < FX / 2 ? FX / 2 : t / 2, col, a);
}
static void vc_poly(void *c, const int *p, int n, uint32_t col, int a) { rg_poly(c, p, n, col, a); }

static void vis_style(struct SkinWin *w, const struct SkinState *st, uint32_t *dst, int dw, int dh)
{
    static unsigned char grad[5][3];
    static const int pick[5] = { 2, 6, 10, 13, 17 };
    struct RBuf b;
    struct VizCanvas cv;
    struct VizColours vc;
    int i;
    if (!st->viz) return;
    for (i = 0; i < 5; i++) {
        uint32_t c = w->skin->vis[pick[i]];
        grad[i][0] = (unsigned char)(c >> 16); grad[i][1] = (unsigned char)(c >> 8); grad[i][2] = (unsigned char)c;
    }
    vc.grad = (const unsigned char (*)[3])grad;
    vc.cap = w->skin->vis[23] & 0xffffff;
    b.px = dst; b.w = dw; b.h = dh;
    b.cx0 = SCE(24); b.cy0 = SCE(43); b.cx1 = SCE(24 + 76); b.cy1 = SCE(43 + 16);
    if (b.cx1 > dw) b.cx1 = dw;
    if (b.cy1 > dh) b.cy1 = dh;
    if (b.cx1 <= b.cx0 || b.cy1 <= b.cy0) return;
    cv.ctx = &b; cv.rect = vc_rect; cv.rrect = vc_rrect; cv.disc = vc_disc; cv.ring = vc_ring;
    cv.line = vc_line; cv.poly = vc_poly; cv.text = NULL;
    viz_draw(st->viz, &cv, st->vis_mode - SKV_STYLE + 1, b.cx0, b.cy0, b.cx1 - b.cx0, b.cy1 - b.cy0, &vc, st->wave);
}

static void list_text(struct SkinWin *w, const struct SkinState *st, uint32_t *dst, int dw, int dh)
{
    struct RBuf b;
    int l = ply(st), n = pl_rows(), i;
    if (!w->font || !st->pl_name) return;
    b.px = dst; b.w = dw; b.h = dh;
    b.cx0 = SCE(14); b.cx1 = SC(253);
    b.cy0 = SCE(l + 20); b.cy1 = SC(l + SKW_PLH - 38);
    for (i = 0; i < n && st->pl_top + i < st->pl_count; i++) {
        int k = st->pl_top + i, ty = SC(l + 20 + i * 13), tw = 0;
        long len = st->pl_len ? st->pl_len(st->pl_ctx, k) : -1;
        uint32_t c = (k == st->pl_cur ? w->skin->pl_current : w->skin->pl_normal) & 0xffffff;
        char num[16], tbuf[16], line[200];
        const char *nm = st->pl_name(st->pl_ctx, k);
        int base = ty + SC(10), nl;
        /* "12. Name" on the left, the length on the right */
        {
            int v = k + 1, q = 0;
            char t[8];
            do t[q++] = (char)('0' + v % 10); while ((v /= 10) && q < 7);
            nl = 0;
            while (q) num[nl++] = t[--q];
            num[nl++] = '.'; num[nl++] = ' '; num[nl] = 0;
        }
        if (len >= 0) { fmt_time(tbuf, len); tw = rf_width(w->font, tbuf); }
        strcpy(line, num);
        strncat(line, nm ? nm : "", sizeof(line) - 1 - strlen(line));
        rf_text(&b, w->font, SC(14), base, line, SC(253) - SC(14) - (tw ? tw + SC(6) : 0), c, 255);
        if (tw) rf_text(&b, w->font, SC(253) - tw, base, tbuf, tw + SC(1) + 1, c, 255);
    }
}

int skinwin_draw(struct SkinWin *w, const struct SkinState *st, uint32_t *dst, int dw, int dh,
                 struct SkinRect *rects, int force)
{
    int p, n = 0, list_dirty = 0, vis_dirty = 0, all = force || w->full;
    if (!w->fb || !w->skin) return 0;
    FB = w->fb; FBW = SKW_W; FBH = w->h1;

    /* the marquee moves a pixel a tick */
    {
        unsigned long h = strhash(5381, st->title);
        if (h != w->mq_hash) { w->mq_hash = h; w->mq_off = 0; }
        else if (st->title && (int)strlen(st->title) * 5 > 154) w->mq_off = (int)(st->marquee_t % 100000UL);
    }

    if (all) {
        /* the whole picture */
        spr(w->skin, SKS_MAIN, 0, 0, 275, 116, 0, 0);
        if (st->show_eq) spr(w->skin, SKS_EQMAIN, 0, 0, 275, 116, 0, eqy(st));
    }
    for (p = 0; p < P_N; p++) {
        int x, y, pw, ph;
        unsigned long k;
        part_rect(w, st, p, &x, &y, &pw, &ph);
        if (ph < 0) continue;
        k = part_key(w, st, p);
        if (!all && k == last_key[p]) continue;
        last_key[p] = k;
        draw_part(w, st, p);
        if (p == P_PLLIST) list_dirty = 1;
        if (p == P_VIS) vis_dirty = 1;
        if (!all && n < SKW_MAX_RECTS) {
            rects[n].x = (short)SC(x); rects[n].y = (short)SC(y);
            rects[n].w = (short)(SCE(x + pw) - SC(x)); rects[n].h = (short)(SCE(y + ph) - SC(y));
            n++;
            scale_out(w, dst, dw, dh, x, y, pw, ph);
        } else if (!all) {
            all = 2;        /* too many: send everything */
        }
    }
    if (all) {
        scale_out(w, dst, dw, dh, 0, 0, SKW_W, w->h1);
        n = 1;
        rects[0].x = 0; rects[0].y = 0;
        rects[0].w = (short)SCE(SKW_W); rects[0].h = (short)SCE(w->h1);
        list_dirty = 1;
    }
    if (st->show_pl && list_dirty) list_text(w, st, dst, dw, dh);
    if (st->vis_mode >= SKV_STYLE && (vis_dirty || all)) vis_style(w, st, dst, dw, dh);
    w->full = 0;
    return n;
}

/* ---- the mouse ---------------------------------------------------- */

static int in(int x, int y, int rx, int ry, int rw, int rh) { return x >= rx && y >= ry && x < rx + rw && y < ry + rh; }

int skinwin_hit(const struct SkinWin *w, const struct SkinState *st, int x, int y)
{
    int e = eqy(st), l = ply(st), i;
    x = x * 2 / w->half; y = y * 2 / w->half;
    if (y < SKW_MAINH) {
        if (in(x, y, 6, 3, 9, 9)) return SKH_OPTIONS;
        if (in(x, y, 244, 3, 9, 9)) return SKH_MINIMIZE;
        if (in(x, y, 254, 3, 9, 9)) return SKH_SHADE;
        if (in(x, y, 264, 3, 9, 9)) return SKH_CLOSE;
        if (in(x, y, 16, 88, 23, 18)) return SKH_PREV;
        if (in(x, y, 39, 88, 23, 18)) return SKH_PLAY;
        if (in(x, y, 62, 88, 23, 18)) return SKH_PAUSE;
        if (in(x, y, 85, 88, 23, 18)) return SKH_STOP;
        if (in(x, y, 108, 88, 22, 18)) return SKH_NEXT;
        if (in(x, y, 136, 89, 22, 16)) return SKH_EJECT;
        if (in(x, y, 164, 89, 46, 15)) return SKH_SHUFFLE;
        if (in(x, y, 210, 89, 28, 15)) return SKH_REPEAT;
        if (in(x, y, 253, 91, 13, 15)) return SKH_ABOUT;
        if (in(x, y, 219, 58, 23, 12)) return SKH_EQBTN;
        if (in(x, y, 242, 58, 23, 12)) return SKH_PLBTN;
        if (in(x, y, 107, 57, 68, 13)) return SKH_VOLUME;
        if (in(x, y, 177, 57, 38, 13)) return SKH_BALANCE;
        if (in(x, y, 16, 72, 248, 10) && st->pos >= 0) return SKH_POS;
        if (in(x, y, 36, 26, 63, 13)) return SKH_TIME;
        if (in(x, y, 24, 43, 76, 16)) return SKH_VIS;
        return SKH_DRAG;
    }
    if (st->show_eq && y < e + SKW_EQH) {
        y -= e;
        if (in(x, y, 264, 3, 9, 9)) return SKH_EQ_CLOSE;
        if (in(x, y, 14, 18, 26, 12)) return SKH_EQ_ON;
        if (in(x, y, 40, 18, 32, 12)) return SKH_EQ_AUTO;
        if (in(x, y, 217, 18, 44, 12)) return SKH_EQ_PRESETS;
        if (in(x, y, 21, 38, 14, 63)) return SKH_EQ_PRE;
        for (i = 0; i < 10; i++) if (in(x, y, 78 + 18 * i, 38, 14, 63)) return SKH_EQ_BAND0 + i;
        return SKH_DRAG;
    }
    if (st->show_pl && y < l + SKW_PLH) {
        int by = SKW_PLH - 38;
        y -= l;
        if (in(x, y, 264, 3, 9, 9)) return SKH_PL_CLOSE;
        if (in(x, y, 12, 20, 243, SKW_PLH - 58)) return SKH_PL_LIST;
        if (in(x, y, 255, 20, 20, SKW_PLH - 58)) return SKH_PL_SCROLL;
        if (in(x, y, 14, by + 8, 22, 18)) return SKH_PL_ADD;
        if (in(x, y, 43, by + 8, 22, 18)) return SKH_PL_REM;
        if (in(x, y, 72, by + 8, 22, 18)) return SKH_PL_SEL;
        if (in(x, y, 101, by + 8, 22, 18)) return SKH_PL_MISC;
        if (in(x, y, 231, by + 8, 22, 18)) return SKH_PL_LISTBTN;
        if (y >= by + 22 && y < by + 32) {
            static const short ax[7] = { 128, 135, 143, 153, 162, 170, 179 };
            for (i = 0; i < 6; i++) if (x >= ax[i] && x < ax[i + 1]) return SKH_PL_PREV + i;
        }
        return SKH_DRAG;
    }
    return SKH_DRAG;            /* the status line */
}

int skinwin_value(const struct SkinWin *w, const struct SkinState *st, int what, int x, int y)
{
    int v;
    x = x * 2 / w->half; y = y * 2 / w->half;
    switch (what) {
    case SKH_VOLUME: v = (x - 107 - 7) * 1000 / 54; break;
    case SKH_BALANCE: v = (x - 177 - 7) * 1000 / 24; break;
    case SKH_POS: v = (x - 16 - 14) * 1000 / 219; break;
    case SKH_PL_LIST:
        v = (y - ply(st) - 20) / 13 + st->pl_top;
        return v < st->pl_count ? v : -1;
    case SKH_PL_SCROLL: {
        int n = pl_rows(), track = SKW_PLH - 58 - 18;
        if (st->pl_count <= n) return 0;
        v = (y - ply(st) - 20 - 9) * (st->pl_count - n) / track;
        return v < 0 ? 0 : v > st->pl_count - n ? st->pl_count - n : v;
    }
    default:
        if (what == SKH_EQ_PRE || (what >= SKH_EQ_BAND0 && what < SKH_EQ_BAND0 + 10)) {
            int t = y - eqy(st) - 38 - 5;          /* the thumb's middle */
            v = 12 - (t * 24 + 25) / 51;
            return v < -12 ? -12 : v > 12 ? 12 : v;
        }
        return 0;
    }
    return v < 0 ? 0 : v > 1000 ? 1000 : v;
}
