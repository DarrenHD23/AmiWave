/*
 * AmiWave PowerPC module - the few C library functions the decoder needs.
 * The module runs without any C library, so these are all there is.
 */
#include <stddef.h>

#define HIDDEN __attribute__((visibility("hidden")))

HIDDEN void *memcpy(void *d, const void *s, size_t n)
{
    unsigned char *dp = d;
    const unsigned char *sp = s;
    if ((((unsigned long)dp | (unsigned long)sp) & 3) == 0) {
        while (n >= 4) {
            *(unsigned long *)dp = *(const unsigned long *)sp;
            dp += 4; sp += 4; n -= 4;
        }
    }
    while (n--) *dp++ = *sp++;
    return d;
}

HIDDEN void *memmove(void *d, const void *s, size_t n)
{
    unsigned char *dp = d;
    const unsigned char *sp = s;
    if (dp == sp || n == 0) return d;
    if (dp < sp || dp >= sp + n) return memcpy(d, s, n);
    dp += n; sp += n;
    while (n--) *--dp = *--sp;
    return d;
}

HIDDEN void *memset(void *d, int c, size_t n)
{
    unsigned char *dp = d;
    while (n--) *dp++ = (unsigned char)c;
    return d;
}

HIDDEN int memcmp(const void *a, const void *b, size_t n)
{
    const unsigned char *x = a, *y = b;
    for (; n; n--, x++, y++)
        if (*x != *y) return *x - *y;
    return 0;
}

HIDDEN void abort(void)
{
    for (;;) ;
}

/* only reached through libmad's mad_timer_string(), which we never call */
HIDDEN int sprintf(char *s, const char *fmt, ...)
{
    (void)fmt;
    *s = 0;
    return 0;
}
