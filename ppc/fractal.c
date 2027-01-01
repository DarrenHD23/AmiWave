/*
 * PPCFractal.ppc - PPC Fractal's pictures on the PowerPC, under WarpOS: the
 * 68k (tools/fractals.c) says which fractal, where and in which colours, and
 * copies the finished picture to the screen. Built and loaded like
 * AmiWave.ppc: the same entry (entry.S), job and file format (src/awppc.h).
 */
#include <stdint.h>
#include <string.h>
#include "awppc.h"

#define HIDDEN __attribute__((visibility("hidden")))

typedef uint32_t ULONG; typedef int32_t LONG; typedef uint16_t UWORD; typedef int16_t WORD; typedef uint8_t UBYTE;
#define GW_MAX 320
#define GH_MAX 240
#include "../tools/fractal.h"
#define AW_FRACTAL_PICTURES
#include "../tools/fractalpic.h"

static void dc_flush(const void *p, unsigned long len)
{
    unsigned long a = (unsigned long)p & ~31UL, e = (unsigned long)p + len;
    for (; a < e; a += 32) __asm__ volatile("dcbf 0,%0" : : "r"(a) : "memory");
    __asm__ volatile("sync" : : : "memory");
}

static unsigned long tb(void)
{
    unsigned long t;
    __asm__ volatile("mftb %0" : "=r"(t));
    return t;
}

HIDDEN long aw_ppc_main(struct AWPPCJob *j)
{
    unsigned long t0 = tb();
    long r = AWPPC_ERR_CMD;
    dc_flush(j, sizeof(*j));                    /* the job as the 68k wrote it */
    j->version = AWPPC_VERSION;
    if (j->cmd == AWPPC_CMD_LAYOUT) {
        j->pad[0] = FP_VERSION;
        j->pad[1] = FP_WORDS;
        j->pad[2] = NTYPES;
        r = AWPPC_OK;
    } else if (j->cmd == AWPPC_CMD_FRACTAL && j->in_len == FP_WORDS * 4) {
        const ULONG *p = (const ULONG *)j->in;
        dc_flush(p, j->in_len);
        if (p[FP_MOD] <= 4096 + 15 && p[FP_H] <= 4096 &&
            p[FP_MOD] * p[FP_H] * (p[FP_DEEP] ? 4 : 1) <= j->out_max && fp_render(p, (void *)j->out)) {
            dc_flush((void *)j->out, p[FP_MOD] * p[FP_H] * (p[FP_DEEP] ? 4 : 1));
            r = AWPPC_OK;
        }
    }
    j->status = r;
    j->pad[4] = t0;                             /* how long it worked, by its own clock */
    j->pad[5] = tb();
    dc_flush(j, sizeof(*j));
    return r;
}
