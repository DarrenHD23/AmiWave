/*
 * A large enough stack however a classic 68k program is started: an icon gives
 * it 32 KB, a Shell often only 4. (libnix's __stack does nothing with the
 * compiler used here.) At the end of the program's main file:
 *   AW_MAIN(real_main)           with int real_main(int argc, char **argv)
 * runs it on a stack of its own if it was given less than 30000 bytes.
 */
#ifndef AW_BIGSTACK_H
#define AW_BIGSTACK_H
#if defined(__mc68000__) && !defined(__AROS__) && !defined(__MORPHOS__)
#include <exec/memory.h>
#include <exec/tasks.h>
#include <proto/exec.h>

#define AW_STACK_LEAST 30000
#define AW_STACK_NEW   65536

/* StackSwap(), fn(argc, argv), StackSwap() again. In assembler, as nothing may
   be looked for on the old stack meanwhile; what is kept is in registers */
int aw_on_stack(int (*fn)(int, char **), int argc, char **argv, struct StackSwapStruct *s) __asm("aw_on_stack");
__asm(".text\n"
      "	.even\n"
      "	.globl aw_on_stack\n"
      "aw_on_stack:\n"
      "	moveml d2-d3/a2-a3/a6,sp@-\n"
      "	movel sp@(24),a2\n"
      "	movel sp@(28),d2\n"
      "	movel sp@(32),a3\n"
      "	movel sp@(36),d3\n"
      "	movel d3,a0\n"
      "	movel 4:w,a6\n"
      "	jsr a6@(-732:W)\n"
      "	movel a3,sp@-\n"
      "	movel d2,sp@-\n"
      "	jsr a2@\n"
      "	addql #8,sp\n"
      "	movel d0,d2\n"
      "	movel d3,a0\n"
      "	movel 4:w,a6\n"
      "	jsr a6@(-732:W)\n"
      "	movel d2,d0\n"
      "	moveml sp@+,d2-d3/a2-a3/a6\n"
      "	rts\n");

static UBYTE *aw_stack_mem;             /* the stack of its own, if it has one */

static int aw_main(int (*fn)(int, char **), int argc, char **argv)
{
    static struct StackSwapStruct s;            /* (not on either stack) */
    struct Task *me = FindTask(NULL);
    UBYTE *mem;
    int rc;
    if ((ULONG)me->tc_SPUpper - (ULONG)me->tc_SPLower >= AW_STACK_LEAST) return fn(argc, argv);
    mem = AllocVec(AW_STACK_NEW, MEMF_PUBLIC);
    if (!mem) return 20;
    s.stk_Lower = mem;
    s.stk_Upper = (ULONG)(mem + AW_STACK_NEW);
    s.stk_Pointer = (APTR)(mem + AW_STACK_NEW - 16);
    aw_stack_mem = mem;
    rc = aw_on_stack(fn, argc, argv, &s);
    FreeVec(mem);
    return rc;
}
#define AW_MAIN(fn) int main(int argc, char **argv) { return aw_main(fn, argc, argv); }
#else
#define AW_MAIN(fn) int main(int argc, char **argv) { return fn(argc, argv); }
#endif
#endif
