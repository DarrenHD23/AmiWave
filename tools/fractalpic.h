/*
 * A whole fractal picture in one go: the grid worked out (with floats) and
 * the window's pixels drawn from it. For PPC Fractal: in PPCFractal.ppc on the
 * PowerPC card (ppc/fractal.c), and in the program itself on AmigaOS 4 and
 * MorphOS. Before it: fractal.h
 */
#ifndef AW_FRACTALPIC_H
#define AW_FRACTALPIC_H

/* what a picture needs, in longs */
#define FP_VERSION 1
enum { FP_MAGIC = 0, FP_TYPE, FP_GW, FP_GH, FP_TURNS, FP_SYM, FP_W, FP_H,       /* the grid, the picture's size */
       FP_MOD, FP_DEEP, FP_PSIZE,       /* pixels from line to line; 1: 0xRRGGBB longs, 0: pen bytes; size of a pixel */
       FP_JOB = 16, FP_LUT = 32, FP_WORDS = 32 + NLUT };

#ifdef AW_FRACTAL_PICTURES
#define FC_NAME fp_line
#define FC_FLOAT
#include "fractalcalc.h"

/* TRUE: the picture is in out (FP_MOD * FP_H pixels) */
static int fp_render(const ULONG *p, void *out)
{
    static UWORD grid[GW_MAX * GH_MAX];
    static ULONG answer[GW_MAX * 3 / 2 * GH_MAX];
    static UBYTE lut1[NLUT];
    static const struct FType *tables_are;
    struct FJob job;
    struct Frac f;
    ULONG type = p[FP_TYPE], gw = p[FP_GW], gh = p[FP_GH], turns = p[FP_TURNS], sym = p[FP_SYM], w = p[FP_W], h = p[FP_H], i;

    if (p[FP_MAGIC] != FP_VERSION || type >= (ULONG)NTYPES || gw < 8 || gw > GW_MAX || gh < 8 || gh > GH_MAX ||
        ((gw | gh) & 1) || turns < 2 || turns > TURNS_MAX || !w || !h || w > 4096 || h > 4096 || p[FP_MOD] < w ||
        p[FP_PSIZE] < 1 || p[FP_PSIZE] > 4) return 0;
    for (i = 0; i < FJOB_LONGS; i++) ((ULONG *)&job)[i] = p[FP_JOB + i];
    if (job.points + 2 != gw || job.lines + 2 != (sym ? gh / 2 : gh) || job.turns + 2 != turns) return 0;
    if (tables_are != &ftype[type]) { tables_are = &ftype[type]; make_tables(tables_are); }
    for (i = 0; i < job.lines + 2; i++) fp_line(&job, (int)i, answer + i * (gw + gw / 2));
    take_grid(grid, answer, (int)gw, (int)gh, (int)turns, ftype[type].kernel, (int)sym);
    f.was = f.now = grid;
    f.gw = (int)gw;
    f.gh = (int)gh;
    if (p[FP_DEEP])
        draw_pixels(&f, 256, 4096, 0, 0, (int)w, (int)h, (int)p[FP_PSIZE], p + FP_LUT, (ULONG *)out, 0, 0, (int)p[FP_MOD]);
    else {
        for (i = 0; i < NLUT; i++) lut1[i] = (UBYTE)p[FP_LUT + i];
        draw_pixels(&f, 256, 4096, 0, 0, (int)w, (int)h, (int)p[FP_PSIZE], 0, 0, lut1, (UBYTE *)out, (int)p[FP_MOD]);
    }
    return 1;
}
#endif
#endif
