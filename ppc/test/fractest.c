/*
 * PPCFractal.ppc checked in qemu: every type, near and far, as the 68k asks for
 * it (RunPPC's call and all), against the same sums on this machine.
 *   PowerPC:  fractest PPCFractal.ppc pictures.raw   draws them with the module
 *   host:     fractest pictures.raw                  compares with its own
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
typedef uint32_t ULONG; typedef int32_t LONG; typedef uint16_t UWORD; typedef int16_t WORD; typedef uint8_t UBYTE;
#define GW_MAX 320
#define GH_MAX 240
#include "../../tools/fractal.h"
#define AW_FRACTAL_PICTURES
#include "../../tools/fractalpic.h"
#include "awppc.h"

enum { W = 203, H = 150, MOD = 208 };

/* picture n of type k: 0 the whole, 1 and 2 flown in, 3 as pens, 2 x 2 */
static void ask(ULONG *p, int k, int n)
{
    const struct FType *t = &ftype[k];
    struct FView v;
    struct FJob j;
    int i, gw = n == 2 ? 320 : 160, gh = n == 2 ? 236 : 118, sym = !n && t->flags & F_SYM && !(t->flags & F_POINT), turns = t->turns;
    memset(&v, 0, sizeof v);
    memset(&j, 0, sizeof j);
    memset(p, 0, FP_WORDS * 4);
    v.h = zoomed(t->h, n * 2L << 16);
    if (t->flags & F_POINT) { v.x = n ? t->spot[0].x : t->cx; v.y = n ? t->spot[0].y : t->cy; }
    if (n) { v.rot = 5000 * n; turns += n * 8; }
    make_job(&j, t, gw, gh, &v, t->cx, t->cy, turns, sym);
    p[FP_MAGIC] = FP_VERSION; p[FP_TYPE] = k; p[FP_GW] = gw; p[FP_GH] = gh; p[FP_TURNS] = turns; p[FP_SYM] = sym;
    p[FP_W] = W; p[FP_H] = H; p[FP_MOD] = MOD; p[FP_DEEP] = n != 3; p[FP_PSIZE] = n == 3 ? 2 : 1;
    for (i = 0; i < FJOB_LONGS; i++) p[FP_JOB + i] = ((ULONG *)&j)[i];
    for (i = 0; i < NLUT; i++) {
        int c, b;
        shade(i, t, 100, 0, 256, &c, &b);
        p[FP_LUT + i] = n == 3 ? (ULONG)(c >> 4) : theme_rgb(k % NTHEMES, c, b);
    }
}

#ifdef __powerpc__
#include <sys/mman.h>
typedef long (*entry_fn)(struct AWPPCJob *);
int main(int argc, char **argv)
{
    FILE *fh = fopen(argv[1], "rb"), *of = fopen(argv[2], "wb");
    struct AWPPCFileHeader hd;
    unsigned long *rel, k;
    unsigned char *mem;
    entry_fn entry;
    struct AWPPCJob *j;
    ULONG *p, *out;
    int t, n, i;
    fread(&hd, sizeof(hd), 1, fh);
    rel = malloc(hd.nrelocs * 8);
    fread(rel, 8, hd.nrelocs, fh);
    mem = mmap(0, (hd.mem_size + 4095) & ~4095, PROT_READ | PROT_WRITE | PROT_EXEC, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    fread(mem, 1, hd.image_size, fh);
    for (k = 0; k < hd.nrelocs; k++) *(unsigned long *)(mem + rel[k * 2]) = (unsigned long)mem + rel[k * 2 + 1];
    __builtin___clear_cache((char *)mem, (char *)mem + hd.mem_size);
    entry = (entry_fn)(mem + hd.entry);
    posix_memalign((void **)&j, 32, sizeof(*j));
    posix_memalign((void **)&p, 32, FP_WORDS * 4);
    posix_memalign((void **)&out, 32, MOD * H * 4 + 64);
    memset(j, 0, sizeof(*j));
    j->stack_top = (unsigned long)malloc(65536) + 65536 - 64;
    j->cmd = AWPPC_CMD_LAYOUT;
    if (entry(j) != AWPPC_OK || j->pad[0] != FP_VERSION || j->pad[1] != FP_WORDS || j->pad[2] != NTYPES) return 1;
    for (t = 0; t < NTYPES; t++) for (n = 0; n < 4; n++) {
        ask(p, t, n);
        memset(out, 0xa5, MOD * H * 4 + 64);
        j->cmd = AWPPC_CMD_FRACTAL;
        j->in = (unsigned long)p; j->in_len = FP_WORDS * 4;
        j->out = (unsigned long)out; j->out_max = MOD * H * (n == 3 ? 1 : 4);
        if (entry(j) != AWPPC_OK) { printf("%s %d: refused\n", ftype[t].name, n); return 1; }
        for (i = (n == 3 ? MOD * H / 4 : MOD * H); i < MOD * H + 16; i++)
            if (out[i] != 0xa5a5a5a5) { printf("%s %d: wrote past the end\n", ftype[t].name, n); return 1; }
        if (fwrite(out, 1, j->out_max, of) != j->out_max) return 1;
    }
    /* and what it must not do */
    ask(p, 0, 0); p[FP_GW] = 5000;
    if (entry(j) == AWPPC_OK) return 1;
    ask(p, 0, 0); j->out_max = 100;
    if (entry(j) == AWPPC_OK) return 1;
    fclose(of);
    printf("%d pictures\n", NTYPES * 4);
    return 0;
}
#else
int main(int argc, char **argv)
{
    static ULONG p[FP_WORDS], mine[MOD * H];
    static unsigned char file[MOD * H * 4];
    FILE *fh = fopen(argv[1], "rb");
    int t, n, x, y, bad = 0;
    for (t = 0; t < NTYPES; t++) for (n = 0; n < 4; n++) {
        int off = 0, size = MOD * H * (n == 3 ? 1 : 4), lit = 0;
        ask(p, t, n);
        memset(mine, 0, sizeof mine);
        if (!fp_render(p, mine) || fread(file, 1, size, fh) != (size_t)size) { printf("%s %d: none\n", ftype[t].name, n); return 1; }
        for (y = 0; y < H; y++) for (x = 0; x < W; x++) {
            int i = y * MOD + x, d = 0, c;
            if (n == 3) { d = abs(((UBYTE *)mine)[i] - file[i]); if (d > 32) d = 64 - d; d *= 8; lit |= file[i]; }
            else for (c = 0; c < 3; c++) {
                int e = abs((int)(mine[i] >> (16 - 8 * c) & 255) - file[i * 4 + 1 + c]);
                if (e > d) d = e;
                lit |= file[i * 4 + 1 + c];
            }
            off += d > 24;
        }
        /* (rounding differs a little: a point at the edge may go either way;
           flown into the middle of a Julia set it is all dark) */
        if (off * 100 > W * H * 3 || (!lit && !n)) { printf("%s %d: %d of %d pixels differ\n", ftype[t].name, n, off, W * H); bad++; }
    }
    printf("%d pictures, %d wrong\n", NTYPES * 4, bad);
    return bad != 0;
}
#endif
