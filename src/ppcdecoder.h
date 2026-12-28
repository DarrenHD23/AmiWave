/*
 * AmiWave - PowerPC (WarpOS) MP3 decoder backend, 68k side
 */
#ifndef AW_PPCDECODER_H
#define AW_PPCDECODER_H

#include <exec/types.h>
#include "awppc.h"

#define PPC_STAGING 16384
/* The PPC writes its sound into memory of its own (on PCI cards like the
   Sonnet it reaches Amiga memory only slowly, and can't flush it from its
   cache); the 68k copies it on */
#define PPC_PCM_FRAMES 4096

struct PPCDecoder {
    struct Library  *base;          /* powerpc.library                     */
    UBYTE           *module;        /* loaded AmiWave.ppc                  */
    ULONG            entry;         /* address of the entry point          */
    struct AWPPCJob *job;
    UBYTE           *stack;
    UBYTE           *heap;
    UBYTE           *staging;       /* input for the PPC, PPC_STAGING bytes */
    WORD            *pcm;           /* the PPC's output, PPC_PCM_FRAMES stereo frames */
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

/* ---- drawing on the PowerPC ----
   The GUI loads its own copy of the module and lets the PPC run the smooth
   renderer (hqrender.c) into the GUI's pixel buffer. */
struct HQState;
struct PPCGfx;

/* max_pixels: the largest window it will draw (the screen size).
   NULL and a reason in err (128 bytes) on failure. */
struct PPCGfx *ppcgfx_open(ULONG max_pixels, char *err);
void ppcgfx_close(struct PPCGfx *g);
/* draws like hq_render(); fills in st's dirty rectangles. FALSE on failure. */
BOOL ppcgfx_render(struct PPCGfx *g, struct HQState *st, ULONG *px);
/* the same in two halves: start returns at once and the PPC draws while
   the 68k does other things; finish waits for it and fills st's dirty
   rectangles. px must stay untouched in between. */
BOOL ppcgfx_start(struct PPCGfx *g, const struct HQState *st, ULONG *px);
BOOL ppcgfx_busy(struct PPCGfx *g);
BOOL ppcgfx_finish(struct PPCGfx *g, struct HQState *st);
int ppcgfx_busy_pm(struct PPCGfx *g);  /* drawing's share of the PowerPC, 0.1% units */
/* forgets the cached background, overlay and glyphs */
void ppcgfx_free(struct PPCGfx *g);

#endif
