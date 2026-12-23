/*
 * AmiWave - MHI driver calls (68k register conventions, from mhi_lib.fd):
 *   MHIAllocDecoder(task,mhisignal)(a0,d0)        -30
 *   MHIFreeDecoder(handle)(a3)                    -36
 *   MHIQueueBuffer(handle,buffer,size)(a3,a0,d0)  -42
 *   MHIGetEmpty(handle)(a3)                       -48
 *   MHIGetStatus(handle)(a3)                      -54
 *   MHIPlay(handle)(a3)                           -60
 *   MHIStop(handle)(a3)                           -66
 *   MHIPause(handle)(a3)                          -72
 *   MHIQuery(query)(d1)                           -78
 *   MHISetParam(handle,param,value)(a3,d0,d1)     -84
 */
#include "platform.h"
#include <exec/types.h>
#include "mhi.h"

const unsigned char mhi_eq_band[MHI_EQ_BANDS] = {
    MHIP_BAND1, MHIP_BASS, 10, MHIP_MIDBASS, 11, MHIP_MID, 12, MHIP_MIDHIGH, 13, MHIP_TREBLE
};

const signed char mhi_eq_preset[NEQ][MHI_EQ_BANDS] = {
    /*  32   64  125  250  500   1k   2k   4k   8k  16k   (dB) */
    {   0,   0,   0,   0,   0,   0,   0,   0,   0,   0 },   /* flat         */
    {   6,   5,   4,   2,   0,   0,   0,   0,   0,   0 },   /* bass boost   */
    {   0,   0,   0,   0,   0,   0,   2,   4,   5,   6 },   /* treble boost */
    {   6,   4,   2,   0,  -1,  -1,   0,   2,   4,   5 },   /* loudness     */
    {  -2,  -2,  -1,   0,   2,   3,   3,   2,   0,  -1 },   /* vocal        */
    {   4,   3,   1,  -1,  -2,  -1,   1,   3,   4,   4 },   /* rock         */
};

const char *const mhi_eq_name[NEQ] = { "Flat", "Bass boost", "Treble boost", "Loudness", "Vocal", "Rock" };

#ifdef AW_HAVE_MHI

#define CLOB "d1", "a0", "a1", "cc", "memory"

APTR mhi_alloc_decoder(struct Library *b, struct Task *task, ULONG sigmask)
{
    register ULONG d0 __asm("d0") = sigmask;
    register struct Task *a0 __asm("a0") = task;
    register struct Library *a6 __asm("a6") = b;
    __asm volatile ("jsr a6@(-30:W)" : "+r"(d0), "+r"(a0) : "r"(a6) : "d1", "a1", "cc", "memory");
    return (APTR)d0;
}

#define H_CALL(lvo, h) do { \
    register APTR a3 __asm("a3") = (h); \
    register struct Library *a6 __asm("a6") = b; \
    register ULONG d0 __asm("d0"); \
    __asm volatile ("jsr a6@(" #lvo ":W)" : "=r"(d0) : "r"(a3), "r"(a6) : CLOB); \
    res = d0; } while (0)

void mhi_free_decoder(struct Library *b, APTR h) { ULONG res; H_CALL(-36, h); (void)res; }
APTR mhi_get_empty(struct Library *b, APTR h)    { ULONG res; H_CALL(-48, h); return (APTR)res; }
ULONG mhi_get_status(struct Library *b, APTR h)  { ULONG res; H_CALL(-54, h); return res & 0xff; }
void mhi_play(struct Library *b, APTR h)         { ULONG res; H_CALL(-60, h); (void)res; }
void mhi_stop(struct Library *b, APTR h)         { ULONG res; H_CALL(-66, h); (void)res; }
void mhi_pause(struct Library *b, APTR h)        { ULONG res; H_CALL(-72, h); (void)res; }

BOOL mhi_queue_buffer(struct Library *b, APTR h, APTR buf, ULONG size)
{
    register APTR a3 __asm("a3") = h;
    register APTR a0 __asm("a0") = buf;
    register ULONG d0 __asm("d0") = size;
    register struct Library *a6 __asm("a6") = b;
    __asm volatile ("jsr a6@(-42:W)" : "+r"(d0), "+r"(a0) : "r"(a3), "r"(a6) : "d1", "a1", "cc", "memory");
    return (d0 & 0xffff) != 0;
}

ULONG mhi_query(struct Library *b, ULONG q)
{
    register ULONG d1 __asm("d1") = q;
    register struct Library *a6 __asm("a6") = b;
    register ULONG d0 __asm("d0");
    __asm volatile ("jsr a6@(-78:W)" : "=r"(d0), "+r"(d1) : "r"(a6) : "a0", "a1", "cc", "memory");
    return d0;
}

void mhi_set_param(struct Library *b, APTR h, UWORD param, ULONG value)
{
    register APTR a3 __asm("a3") = h;
    register ULONG d0 __asm("d0") = param;
    register ULONG d1 __asm("d1") = value;
    register struct Library *a6 __asm("a6") = b;
    __asm volatile ("jsr a6@(-84:W)" : "+r"(d0), "+r"(d1) : "r"(a3), "r"(a6) : "a0", "a1", "cc", "memory");
}

#else   /* no MHI drivers on this system */

APTR mhi_alloc_decoder(struct Library *b, struct Task *t, ULONG s) { (void)b; (void)t; (void)s; return NULL; }
void mhi_free_decoder(struct Library *b, APTR h) { (void)b; (void)h; }
BOOL mhi_queue_buffer(struct Library *b, APTR h, APTR p, ULONG n) { (void)b; (void)h; (void)p; (void)n; return FALSE; }
APTR mhi_get_empty(struct Library *b, APTR h) { (void)b; (void)h; return NULL; }
ULONG mhi_get_status(struct Library *b, APTR h) { (void)b; (void)h; return MHIF_STOPPED; }
void mhi_play(struct Library *b, APTR h) { (void)b; (void)h; }
void mhi_stop(struct Library *b, APTR h) { (void)b; (void)h; }
void mhi_pause(struct Library *b, APTR h) { (void)b; (void)h; }
ULONG mhi_query(struct Library *b, ULONG q) { (void)b; (void)q; return 0; }
void mhi_set_param(struct Library *b, APTR h, UWORD p, ULONG v) { (void)b; (void)h; (void)p; (void)v; }

#endif
