/*
 * DSP Galaxy's sums (galaxy.h), every scene: for the machine this is built on
 * and, by the Amiga's compiler, to run under vamos. Both must print the same.
 *   gcc -DHOST -Isrc -o t tools/galaxycheck.c
 */
#include <stdio.h>
#include <string.h>
#ifdef HOST
typedef unsigned char UBYTE; typedef unsigned short UWORD; typedef short WORD; typedef unsigned int ULONG; typedef int LONG;
#else
#include <exec/types.h>
#include "bigstack.h"
#endif
#include "fractal.h"
#include "galaxy.h"

static ULONG sum;
static void mix(ULONG v) { sum = (sum << 5 | sum >> 27) + v; }

#define W 120
#define H 90
static ULONG mem[NMAX * 6], mass[SMAX + 8], lut[256], pix[W * H], sky4[W * H / 4];
static struct GOut out[NMAX];
static UBYTE fade[256], lut1[256], pix1[W * H];
static struct Galaxy g;

static int real_main(int argc, char **argv)
{
    int k, many, i, t, bad = 0;
    UBYTE *sky = (UBYTE *)sky4;
    (void)argc; (void)argv;
    g.star = mem;
    for (k = 0; k < NSCENES; k++) for (many = 0; many < 3; many++) {
        struct GView v;
        struct GJob j;
        LONG far = 0, p[3], q[3];
        sum = 0;
        g_rnd = 1000 + k;
        make_scene(&g, k, many);
        v.yaw = 5000 * k; v.tilt = scene_of[k].tilt; v.wide = scene_of[k].wide;
        for (i = 0; i < 20; i++) {
            from_view(&v, (LONG)g_dice(100000) - 50000, (LONG)g_dice(100000) - 50000, p);
            from_view(&v, (LONG)g_dice(40000) - 20000, (LONG)g_dice(40000) - 20000, q);
            throw_star(&g, p, q, 5033165);
        }
        if (g.n > NMAX || g.s > SMAX || g.nthrown > 16) bad++;
        memset(&j, 0, sizeof(j));
        make_gjob(&j, &g, &v, 900, 4200, 300 + 100 * many, 200, 1, 1 + (k & 1), mass);
        if ((j.batches + 2) * j.n > SMAX || (int)((j.batches + 2) * j.n) < g.s || (int)((j.blocks + 2) * BLOCK) < g.n ||
            (j.blocks + 2) * BLOCK > NMAX) bad++;
        for (i = 0; i < GJOB_LONGS; i++) mix(((ULONG *)&j)[i]);
        for (i = 0; i < g.s; i++) mix(mass[i]);
        for (i = 0; i < g.n * 6; i++) {
            LONG a = unieee(mem[i], 16);
            mix(mem[i]);
            if (a < 0) a = -a;
            if (a > far) far = a;
        }
        for (i = 0; i < g.n; i++) mix(g.cls[i]);
        /* the painting: whatever the DSP says, never outside */
        memset(sky4, 0, sizeof(sky4));
        for (t = 0; t < 3; t++) {
            make_fade(fade, t);
            for (i = 0; i < 256; i++) { lut[i] = gcolour((k + t) % NGTHEMES, i, t * 100, 256 - t * 50); lut1[i] = (UBYTE)(i * 7); }
            for (i = 0; i < g.n; i++) {
                int wild = g_dice(8) == 0;
                out[i].x = (WORD)(wild ? g_dice(65536) - 32768 : g_dice(W * 8));
                out[i].y = (WORD)(wild ? g_dice(65536) - 32768 : g_dice(H * 8));
                out[i].near = (WORD)(wild ? g_dice(65536) - 32768 : 200 + g_dice(900));
                out[i].fast = (WORD)g_dice(400);
            }
            draw_stars(sky, W, H, W, out, &g, t & 1, 600, 200 * t);
            for (i = 0; i < W * H; i++) mix(sky[i]);
            show_stars(sky, W, H, W, fade, lut, pix, W, NULL, NULL);
            show_stars(sky, W, H, W, fade, NULL, NULL, W, lut1, pix1);
            for (i = 0; i < W * H; i++) mix(pix[i] + pix1[i]);
        }
        printf("%-20s %4d stars, %3d heavy, up to %ld.%02ld, %08lx\n", scene_of[k].name, g.n, g.s, (long)(far >> 16),
               (long)((far & 65535) * 100 >> 16), (unsigned long)sum);
    }
    printf("%d wrong\n", bad);
    return bad ? 5 : 0;
}

#ifdef HOST
int main(void) { return real_main(0, NULL); }
#else
AW_MAIN(real_main)
#endif
