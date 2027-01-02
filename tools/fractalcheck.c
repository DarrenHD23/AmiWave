/*
 * The Fractals' sums as the Amiga's compiler makes them: prints what comes out
 * for every type and many views. Built for the Amiga (run under vamos) and for
 * this machine, both must print the same:
 *   gcc -DHOST -Isrc -o t tools/fractalcheck.c -lm && ./t > a; vamos FractalCheck > b; cmp a b
 */
#include <stdio.h>
#include <string.h>
#ifdef HOST
#include <stdint.h>
typedef uint32_t ULONG; typedef int32_t LONG; typedef uint16_t UWORD; typedef int16_t WORD; typedef uint8_t UBYTE; typedef int BOOL;
#else
#include <exec/types.h>
#endif
#define FRACTAL_DSP
#define DSPBUF_LONGS (160 * 3 / 2 * (128 / 2))
#include "fractal.h"
#define FC_NAME calc_int
#include "fractalcalc.h"
static int set_type, set_auto = 1, set_beat = 1;
struct Window;
static void settle(struct Window *w, int keep) { (void)w; (void)keep; }
#include "fractalview.h"

static ULONG sum;
static void mix(const void *p, int n, int each)     /* the same whatever the byte order */
{
    int i;
    for (i = 0; i < n; i++)
        sum = (sum << 5 | sum >> 27) ^ (each == 4 ? ((const ULONG *)p)[i] : each == 2 ? ((const UWORD *)p)[i] : ((const UBYTE *)p)[i]);
}

static UWORD grid[GW_MAX * GH_MAX];
static ULONG answer[GW_MAX * 3 / 2 * 96], pix[96 * 64], lut[NLUT];

#ifndef HOST
#include "bigstack.h"
#endif

/* what it runs on: this much is used, and must be there (bigstack.h; vamos
   starts it with 4 KB) */
static int deep_enough(void)
{
#ifndef HOST
    struct Task *me = FindTask(NULL);
    /* (vamos moves to the new stack but leaves tc_SPLower as it was) */
    ULONG here = (ULONG)&me, low = aw_stack_mem ? (ULONG)aw_stack_mem : (ULONG)me->tc_SPLower;
    if (here < low || here > low + 1000000 || here - low < 9000) return 0;
#endif
    {
        volatile UBYTE room[20000];             /* (here may be below it: 9000 more) */
        int i, n = 0;
        for (i = 0; i < 20000; i++) room[i] = (UBYTE)i;
        for (i = 0; i < 20000; i++) n += room[i] == (UBYTE)i;
        return n == 20000;
    }
}

static int real_main(int argc, char **argv)
{
    static const int size[4][2] = { { 288, 200 }, { 200, 300 }, { 600, 200 }, { 100, 70 } };
    struct Beat b;
    struct Frac f;
    int t, k, i;
    (void)argc; (void)argv;
    printf("stack: %s\n", deep_enough() ? "enough" : "TOO SMALL");
    memset(&b, 0, sizeof(b));
    points = 6000;
    for (t = 0; t < NTYPES; t++) {
        new_type(t);
        sum = 0;
        for (k = 0; k < 24; k++) {
            pw = size[k & 3][0];
            ph = size[k & 3][1];
            for (i = 0; i < 60; i++) { beat_feed(&b, 2000 + (i % 12 == 0) * 6000); th += 800 * (12 + b.level / 8); fly(800, &b); }
            if (k > 16) { zoom_at(NULL, (LONG)dice(60000) - 20000, (int)dice(pw), (int)dice(ph)); move_by(NULL, (int)dice(90) - 45, (int)dice(90) - 45); }
            make_work(&b);
            mix(&job, FJOB_LONGS - 1, 4);
            if (k == 0) {
                /* where the grid is, to be read: its edges against the view's middle, 1/1000 */
                LONG x = unieee(job.x, 28), y = unieee(job.y, 28), dx = unieee(job.dxx, 28), dy = unieee(job.dxy, 28);
                LONG mx = x + dx * ((job_w.gw + 1) >> 1) - dy * ((job_w.gh - 1) >> 1);
                LONG my = y + dy * ((job_w.gw + 1) >> 1) + dx * ((job_w.gh - 1) >> 1);
                printf("%-16s %3dx%-3d middle %5ld %5ld, view %5ld %5ld\n", ftype[t].name, job_w.gw, job_w.gh,
                       (long)((mx >> 12) * 1000 / 65536), (long)((my >> 12) * 1000 / 65536),
                       (long)((view.x >> 12) * 1000 / 65536), (long)((view.y >> 12) * 1000 / 65536));
            }
        }
        set_auto = 1;
        /* one small grid all the way to pixels, with the integers */
        points = 2000;
        pw = 96; ph = 64;
        new_type(t);
        make_work(&b);
        make_tables(job_w.t);
        for (i = 0; i < (int)job.lines + 2; i++) calc_int(&job, i, answer + i * (job_w.gw + job_w.gw / 2));
        take_grid(grid, answer, job_w.gw, job_w.gh, job_w.turns, job_w.t->kernel, job_w.sym);
        mix(grid, job_w.gw * job_w.gh, 2);
        for (i = 0; i < NLUT; i++) { int c, d; shade(i, job_w.t, 77, 99, 256, &c, &d); lut[i] = theme_rgb(t % NTHEMES, c, d); }
        f.was = f.now = grid; f.gw = job_w.gw; f.gh = job_w.gh;
        draw_pixels(&f, 256, 4300, 20000, -9000, 96, 64, 1 + t % 3, lut, pix, NULL, NULL, 96);
        mix(pix, 96 * 64, 4);
        points = 6000;
        printf("%-16s %08lx\n", "", (unsigned long)sum);
    }
    /* however fast the DSP: no job is larger than its buffer, also where a
       symmetric type (which needs half of it) gives way to another */
    {
        int bad = 0;
        for (k = 0; k < 6000; k++) {
            if (k % 100 == 0) { pw = 100 + (int)dice(500); ph = 80 + (int)dice(400); }
            if (k % 12 == 0) new_type((int)dice(NTYPES));
            points += (3000 + (LONG)dice(17480) - points) / 4;
            if (dice(3)) fly(400, &b);
            make_work(&b);
            if ((job.points + 2) * 3 / 2 * (job.lines + 2) > DSPBUF_LONGS) bad++;
        }
        printf("%d of %d jobs larger than the DSP's buffer\n", bad, k);
        if (bad) return 5;
    }
    /* manual: what is under the pointer stays there, closer and out again, and nothing moves by itself */
    {
        int bad = 0;
        pw = 288; ph = 200;
        for (t = 0; t < NTYPES; t++) {
            for (k = 0; k < 20; k++) {
                int mx = (int)dice(pw), my = (int)dice(ph), out = k >= 12;
                LONG x0, y0, x1, y1, h, tol;
                struct FView v;
                if (!k) { set_auto = 1; new_type(t); fly(3000, &b); set_auto = 0; }
                turned((LONG)(mx - pw / 2) * (view.h / ph), (LONG)(my - ph / 2) * (view.h / ph), view.rot, &x0, &y0);
                x0 += view.x; y0 += view.y; h = view.h;
                zoom_at(NULL, out ? -(1L << 16) : 1L << 16, mx, my);
                turned((LONG)(mx - pw / 2) * (view.h / ph), (LONG)(my - ph / 2) * (view.h / ph), view.rot, &x1, &y1);
                x1 += view.x; y1 += view.y;
                tol = (h > view.h ? h : view.h) / ph + 300;             /* a pixel */
                if (x1 - x0 > tol || x0 - x1 > tol || y1 - y0 > tol || y0 - y1 > tol) bad++;
                if (out ? view.h < h : view.h > h) bad++;
                v = view;
                fly(5000, &b);
                if (v.x != view.x || v.y != view.y || v.h != view.h || v.rot != view.rot) bad++;
            }
        }
        set_auto = 1;
        printf("by hand: %d wrong\n", bad);
        if (bad) return 5;
    }
    return 0;
}

#ifdef HOST
int main(void) { return real_main(0, NULL); }
#else
AW_MAIN(real_main)
#endif
