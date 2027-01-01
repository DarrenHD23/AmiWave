/* src/dspidle.h's sums: what DSP Monitor shows for dsp3210mpeg.device */
#include <stdio.h>
#include <stdint.h>
typedef uint32_t ULONG;
#define AW_IDLETEST
#include "../src/dspidle.h"
static int bad;
static void is(const char *what, int got, int lo, int hi)
{
    if (got < lo || got > hi) { printf("%s: %d, not %d..%d\n", what, got, lo, hi); bad++; }
}
int main(void)
{
    struct DspIdle d = { 0 };
    ULONG c = 0; int i, p = 0;
    is("first look", dspidle_read(&d, 0, 1000), -1, -1);
    for (i = 0; i < 5; i++) is("nobody counts", dspidle_read(&d, 0, 1000), -1, -1);
    for (i = 0; i < 9; i++) p = dspidle_read(&d, c += 3600, 980);           /* never a pause: still right */
    is("40 % busy", p, 38, 41);
    for (i = 0; i < 3; i++) p = dspidle_read(&d, c += 5900, 980);
    is("idle", p, 0, 2);
    c = 500; is("the device starts afresh", dspidle_read(&d, c, 980), 0, 2);
    for (i = 0; i < 3; i++) p = dspidle_read(&d, c += 3000, 980);
    is("half busy after it", p, 48, 51);
    for (i = 0; i < 3; i++) p = dspidle_read(&d, c, 980);
    is("no idle time at all", p, 100, 100);
    { struct DspIdle e = { 0 };                                             /* opened later: a counter that ran for hours */
      is("late, first look", dspidle_read(&e, 90000000, 3000), -1, -1);
      is("late", dspidle_read(&e, 90000000 + 3000, 1000), 49, 52); }
    { struct DspIdle e = { 0 }; e.max = 4000000000u;                        /* spoiled by the old version */
      dspidle_read(&e, 10, 1000); is("spoiled maximum", dspidle_read(&e, 10 + 3000, 1000), 49, 52); }
    { struct DspIdle e = { 0 };                                             /* a 66 MHz DSP */
      dspidle_read(&e, 0, 1000); c = 0; for (i = 0; i < 3; i++) dspidle_read(&e, c += 8000, 1000);
      is("66 MHz", dspidle_read(&e, c += 4000, 1000), 49, 51); }
    { struct DspIdle e = { 0 }; c = 0xfffffff0u; dspidle_read(&e, c, 1000);
      is("wraps", dspidle_read(&e, c + 3000, 1000), -1, 0); is("after it", dspidle_read(&e, c + 6000, 1000), 49, 52); }
    printf(bad ? "%d wrong\n" : "DSP idle count: right\n", bad);
    return bad != 0;
}
