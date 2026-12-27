/* OS4 start-up tests: which part stops AmiWave before its first line runs.
   Test1: plain newlib start-up.  Test2: the same plus the libraries AmiWave
   has opened for it at start-up (-lauto).  Test3: newlib's printf too. */
#include <proto/exec.h>
#include <proto/dos.h>
#ifdef WITH_AUTO
#include <proto/intuition.h>
#include <proto/graphics.h>
#include <proto/gadtools.h>
#include <proto/asl.h>
#include <proto/diskfont.h>
#include <proto/utility.h>
#endif
#ifdef WITH_PRINTF
#include <stdio.h>
#endif

int main(void)
{
    IDOS->PutStr("Test: main() reached\n");
#ifdef WITH_AUTO
    IDOS->Printf("Test: intuition %lx graphics %lx gadtools %lx asl %lx diskfont %lx utility %lx\n",
                 (ULONG)IIntuition, (ULONG)IGraphics, (ULONG)IGadTools, (ULONG)IAsl,
                 (ULONG)IDiskfont, (ULONG)IUtility);
#endif
#ifdef WITH_PRINTF
    printf("Test: printf works\n");
    fflush(stdout);
#endif
    IDOS->PutStr("Test: done\n");
    return 0;
}

/* Test4: the stack cookie AmiWave has */
#ifdef WITH_COOKIE
static const char stack_cookie[] __attribute__((used)) = "$STACK:262144";
#endif
