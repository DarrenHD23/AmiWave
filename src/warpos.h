/*
 * AmiWave - a PowerPC module under WarpOS, 68k side: loading it and calling
 * it. Shared by AmiWave (ppcdecoder.c) and PPC Fractal (tools/fractals.c).
 * Before it: exec and dos, string.h, aw_strlcpy().
 */
#ifndef AW_WARPOS_H
#define AW_WARPOS_H

#include "awppc.h"

/* powerpc/powerpc.h (WarpOS) */
struct AWPPCArgs {
    APTR  PP_Code;
    LONG  PP_Offset;
    ULONG PP_Flags;
    APTR  PP_Stack;
    ULONG PP_StackSize;
    ULONG PP_Regs[15];
    double PP_FRegs[8];
};
#define PPERR_SUCCESS     0
#define PPF_ASYNC         1        /* RunPPC returns at once; WaitForPPC later */
#define CACHE_ICACHEINV   10
#define LVO_SETCACHE_PPC  (-510)   /* PPC-side SetCache, called via RunPPC */

/* ---- powerpc.library 68k calls (no proto headers needed) --------------- */

static LONG RunPPC(struct Library *base, struct AWPPCArgs *pa)
{
    register LONG d0 __asm("d0");
    register struct Library *a6 __asm("a6") = base;
    register struct AWPPCArgs *a0 __asm("a0") = pa;
    __asm volatile ("jsr a6@(-30:W)"
                    : "=r"(d0), "+r"(a0)
                    : "r"(a6)
                    : "d1", "a1", "fp0", "fp1", "cc", "memory");
    return d0;
}

static LONG WaitForPPC(struct Library *base, struct AWPPCArgs *pa)
{
    register LONG d0 __asm("d0");
    register struct Library *a6 __asm("a6") = base;
    register struct AWPPCArgs *a0 __asm("a0") = pa;
    __asm volatile ("jsr a6@(-36:W)"
                    : "=r"(d0), "+r"(a0)
                    : "r"(a6)
                    : "d1", "a1", "fp0", "fp1", "cc", "memory");
    return d0;
}

static APTR AllocVec32(struct Library *base, ULONG size, ULONG flags)
{
    register APTR d0 __asm("d0");
    register ULONG sz __asm("d0") = size;
    register ULONG fl __asm("d1") = flags;
    register struct Library *a6 __asm("a6") = base;
    __asm volatile ("jsr a6@(-54:W)"
                    : "=r"(d0), "+r"(fl)
                    : "0"(sz), "r"(a6)
                    : "a0", "a1", "fp0", "fp1", "cc", "memory");
    return d0;
}

static void FreeVec32(struct Library *base, APTR mem)
{
    register APTR a1 __asm("a1") = mem;
    register struct Library *a6 __asm("a6") = base;
    __asm volatile ("jsr a6@(-60:W)"
                    : "+r"(a1)
                    : "r"(a6)
                    : "d0", "d1", "a0", "fp0", "fp1", "cc", "memory");
}

static const char *module_error(char *err, const char *name, const char *what)
{
    aw_strlcpy(err, name, 128);
    aw_strlcpy(err + strlen(err), what, 128 - strlen(err));
    return err;
}

/* the module "PROGDIR:<name>" into memory of its own (*mem, to free with
   FreeVec32 also when this fails), ready to be called at *entry */
static BOOL load_module(struct Library *base, const char *name, UBYTE **mem, ULONG *entry, char *err)
{
    struct AWPPCFileHeader h;
    ULONG *rel = NULL, i;
    BPTR fh;
    BOOL ok = FALSE;
    char file[64];

    strcpy(file, "PROGDIR:");
    aw_strlcpy(file + 8, name, sizeof(file) - 8);
    fh = Open((STRPTR)file, MODE_OLDFILE);
    if (!fh) {
        module_error(err, name, " is missing");
        return FALSE;
    }
    if (Read(fh, &h, sizeof(h)) != sizeof(h) || h.magic != AWPPC_MAGIC ||
        h.version != AWPPC_VERSION || h.image_size > h.mem_size || h.mem_size > 4 * 1024 * 1024 ||
        h.entry >= h.image_size || h.nrelocs > 100000) {
        module_error(err, name, " is damaged or the wrong version");
        goto out;
    }
    rel = AllocVec(h.nrelocs * 8 + 8, MEMF_ANY);
    *mem = AllocVec32(base, h.mem_size, MEMF_PUBLIC | MEMF_CLEAR);
    if (!rel || !*mem) {
        module_error(err, name, ": not enough memory");
        goto out;
    }
    if (Read(fh, rel, h.nrelocs * 8) != (LONG)(h.nrelocs * 8) ||
        Read(fh, *mem, h.image_size) != (LONG)h.image_size) {
        module_error(err, name, " can't be read");
        goto out;
    }
    for (i = 0; i < h.nrelocs; i++) {
        ULONG off = rel[i * 2], add = rel[i * 2 + 1];
        if (off + 4 > h.mem_size || (off & 3)) {
            module_error(err, name, " has a bad relocation");
            goto out;
        }
        *(ULONG *)(*mem + off) = (ULONG)*mem + add;
    }
    *entry = (ULONG)*mem + h.entry;
    CacheClearU();
    ok = TRUE;

out:
    if (rel) FreeVec(rel);
    Close(fh);
    return ok;
}

static void icache_invalidate(struct Library *base)
{
    struct AWPPCArgs pa;
    memset(&pa, 0, sizeof(pa));
    pa.PP_Code = base;
    pa.PP_Offset = LVO_SETCACHE_PPC;
    pa.PP_Regs[0] = (ULONG)base;           /* r3: library base   */
    pa.PP_Regs[1] = CACHE_ICACHEINV;       /* r4: what to do     */
    pa.PP_Regs[8] = 0;                     /* r5: start (0: all) */
    pa.PP_Regs[9] = 0;                     /* r6: length         */
    RunPPC(base, &pa);
}

/* one job, waited for: its status */
static LONG call_module(struct Library *base, ULONG entry, struct AWPPCJob *job)
{
    struct AWPPCArgs pa;
    memset(&pa, 0, sizeof(pa));
    pa.PP_Code = (APTR)entry;
    pa.PP_Regs[0] = (ULONG)job;             /* r3 */
    CacheClearU();
    if (RunPPC(base, &pa) != PPERR_SUCCESS) return AWPPC_ERR_CMD;
    return job->status;
}

#endif
