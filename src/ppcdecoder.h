/*
 * AmiWave - PowerPC (WarpOS) MP3 decoder backend, 68k side
 */
#ifndef AW_PPCDECODER_H
#define AW_PPCDECODER_H

#include <exec/types.h>
#include "awppc.h"

#define PPC_STAGING 16384

struct PPCDecoder {
    struct Library  *base;          /* powerpc.library                     */
    UBYTE           *module;        /* loaded AmiWave.ppc                  */
    ULONG            entry;         /* address of the entry point          */
    struct AWPPCJob *job;
    UBYTE           *stack;
    UBYTE           *heap;
    UBYTE           *staging;       /* input for the PPC, PPC_STAGING bytes */
};

/* Opens powerpc.library and loads PROGDIR:AmiWave.ppc. Must be called by
   the process that will decode (WarpOS ties the PPC mirror task to it).
   Returns NULL and an explanation in err (128 bytes) on failure. */
struct PPCDecoder *ppcdec_open(char *err);
void ppcdec_close(struct PPCDecoder *d);

LONG ppcdec_reset(struct PPCDecoder *d);

/* Runs one decode call. Results are in d->job (out_frames, in_taken,
   samplerate, bitrate). Returns the AWPPC_ status. */
LONG ppcdec_decode(struct PPCDecoder *d, const UBYTE *in, ULONG in_len, BOOL eof,
                   WORD *out, ULONG out_max);

#endif
