/*
 * AmiWave - calls into zz9k.library (see zz9k.h)
 */
#include "platform.h"
#include <exec/types.h>
#include "zz9k.h"

struct Library *ZZ9KBase = NULL;

#if defined(__mc68000__)

#define CLOB "d1", "a1", "cc", "memory"

int zz9k_query_service(ULONG id, ZZ9KServiceInfo *info)
{
    register LONG d0 __asm("d0") = id;
    register APTR a0 __asm("a0") = info;
    register struct Library *a6 __asm("a6") = ZZ9KBase;
    __asm volatile ("jsr a6@(-36:W)" : "+r"(d0), "+r"(a0) : "r"(a6) : CLOB);
    return d0;
}

int zz9k_alloc_shared(ULONG length, ULONG align, ULONG flags, ZZ9KShared *buf)
{
    register LONG d0 __asm("d0") = length;
    register ULONG d1 __asm("d1") = align;
    register ULONG d2 __asm("d2") = flags;
    register APTR a0 __asm("a0") = buf;
    register struct Library *a6 __asm("a6") = ZZ9KBase;
    __asm volatile ("jsr a6@(-72:W)" : "+r"(d0), "+r"(d1), "+r"(d2), "+r"(a0) : "r"(a6) : "a1", "cc", "memory");
    return d0;
}

int zz9k_free_shared(ULONG handle)
{
    register LONG d0 __asm("d0") = handle;
    register struct Library *a6 __asm("a6") = ZZ9KBase;
    __asm volatile ("jsr a6@(-78:W)" : "+r"(d0) : "r"(a6) : "d1", "a0", "a1", "cc", "memory");
    return d0;
}

#define CALL_A0A1(lvo, x, y) do {                                          \
    register LONG d0 __asm("d0");                                          \
    register APTR a0 __asm("a0") = (APTR)(x);                              \
    register APTR a1 __asm("a1") = (APTR)(y);                              \
    register struct Library *a6 __asm("a6") = ZZ9KBase;                    \
    __asm volatile ("jsr a6@(" #lvo ":W)" : "=r"(d0), "+r"(a0), "+r"(a1)    \
                    : "r"(a6) : "d1", "cc", "memory");                     \
    return d0; } while (0)

int zz9k_stream_begin(const ZZ9KStreamBeginEx *d, ZZ9KStreamResult *r)
{
    /* the MP3-only Begin takes the same fields without the codec */
    CALL_A0A1(-264, &d->input_ring_handle, r);
}

int zz9k_stream_begin_ex(const ZZ9KStreamBeginEx *d, ZZ9KStreamResult *r) { CALL_A0A1(-348, d, r); }
int zz9k_stream_feed(const ZZ9KStreamFeed *d, ZZ9KStreamResult *r)        { CALL_A0A1(-270, d, r); }

int zz9k_stream_read(ULONG session, ULONG ack, ULONG flags, ZZ9KStreamResult *r)
{
    register LONG d0 __asm("d0") = session;
    register ULONG d1 __asm("d1") = ack;
    register ULONG d2 __asm("d2") = flags;
    register APTR a0 __asm("a0") = r;
    register struct Library *a6 __asm("a6") = ZZ9KBase;
    __asm volatile ("jsr a6@(-276:W)" : "+r"(d0), "+r"(d1), "+r"(d2), "+r"(a0) : "r"(a6) : "a1", "cc", "memory");
    return d0;
}

int zz9k_stream_close(ULONG session, ULONG flags, ZZ9KStreamResult *r)
{
    register LONG d0 __asm("d0") = session;
    register ULONG d1 __asm("d1") = flags;
    register APTR a0 __asm("a0") = r;
    register struct Library *a6 __asm("a6") = ZZ9KBase;
    __asm volatile ("jsr a6@(-282:W)" : "+r"(d0), "+r"(d1), "+r"(a0) : "r"(a6) : "a1", "cc", "memory");
    return d0;
}

#else   /* the ZZ9000 is a 68k Zorro card: other systems go without */

int zz9k_query_service(ULONG id, ZZ9KServiceInfo *info) { (void)id; (void)info; return ZZ9K_UNSUPPORTED; }
int zz9k_alloc_shared(ULONG l, ULONG a, ULONG f, ZZ9KShared *b) { (void)l; (void)a; (void)f; (void)b; return ZZ9K_UNSUPPORTED; }
int zz9k_free_shared(ULONG h) { (void)h; return ZZ9K_UNSUPPORTED; }
int zz9k_stream_begin(const ZZ9KStreamBeginEx *d, ZZ9KStreamResult *r) { (void)d; (void)r; return ZZ9K_UNSUPPORTED; }
int zz9k_stream_begin_ex(const ZZ9KStreamBeginEx *d, ZZ9KStreamResult *r) { (void)d; (void)r; return ZZ9K_UNSUPPORTED; }
int zz9k_stream_feed(const ZZ9KStreamFeed *d, ZZ9KStreamResult *r) { (void)d; (void)r; return ZZ9K_UNSUPPORTED; }
int zz9k_stream_read(ULONG s, ULONG a, ULONG f, ZZ9KStreamResult *r) { (void)s; (void)a; (void)f; (void)r; return ZZ9K_UNSUPPORTED; }
int zz9k_stream_close(ULONG s, ULONG f, ZZ9KStreamResult *r) { (void)s; (void)f; (void)r; return ZZ9K_UNSUPPORTED; }

#endif
