/* Test5/Test6: start-up test linked with all of AmiWave's code.
   Test6 then calls AmiWave's own main (renamed aw_real_main). */
#include <proto/exec.h>
#include <proto/dos.h>
#ifdef CALL_REAL
int aw_real_main(int argc, char **argv);
#endif
int main(int argc, char **argv)
{
    IExec->DebugPrintF("AmiWaveTest: main reached\n");
    IDOS->PutStr("Test: main() reached\n");
#ifdef CALL_REAL
    IDOS->PutStr("Test: calling AmiWave's main\n");
    IExec->DebugPrintF("AmiWaveTest: calling AmiWave main\n");
    {
        int r = aw_real_main(argc, argv);
        IDOS->Printf("Test: AmiWave's main returned %ld\n", (LONG)r);
    }
#endif
    IDOS->PutStr("Test: done\n");
    return 0;
}
