/*
 * AmiWave - interface between the 68k player and the PowerPC decoder
 * module (AmiWave.ppc). Shared by both sides; plain 32-bit big-endian
 * fields only, so the layout is the same for m68k and PowerPC.
 */
#ifndef AW_PPC_H
#define AW_PPC_H

#define AWPPC_MAGIC    0x41575050UL      /* 'AWPP' */
#define AWPPC_VERSION  2

/* ---- module file ("AmiWave.ppc") ----
 *   struct AWPPCFileHeader
 *   ULONG relocs[nrelocs * 2]     offset, addend pairs:
 *                                 *(base + offset) = base + addend
 *   UBYTE image[image_size]       loaded at base; memory is mem_size
 *                                 bytes, the rest cleared (bss)
 */
struct AWPPCFileHeader {
    unsigned long magic;
    unsigned long version;
    unsigned long entry;          /* offset of the entry point          */
    unsigned long image_size;
    unsigned long mem_size;
    unsigned long nrelocs;
};

/* ---- one call ----
 * The 68k side fills a job (32-byte aligned, from AllocVec32) and runs
 * the entry point with RunPPC, job pointer in r3 (PP_Regs[0]).
 */
enum {
    AWPPC_CMD_INIT = 0,           /* set up the decoder in the heap     */
    AWPPC_CMD_DECODE = 1,         /* take input, produce PCM            */
    AWPPC_CMD_RESET = 2,          /* forget the current stream          */
    /* drawing (a separate copy of the module, loaded by the GUI) */
    AWPPC_CMD_GFX_INIT = 3,       /* heap/heap_size: the renderer's memory */
    AWPPC_CMD_GFX_RENDER = 4,     /* in: struct HQState *, out: pixels    */
    AWPPC_CMD_GFX_FREE = 5,       /* drop the caches (smaller window...)  */
    AWPPC_CMD_LAYOUT = 6,         /* pad[]: structure sizes, to compare   */
    /* PPCFractal.ppc (ppc/fractal.c) only */
    AWPPC_CMD_FRACTAL = 7         /* in: FP_ longs (tools/fractalpic.h), out: pixels */
};

enum {
    AWPPC_OK = 0,                 /* output buffer is full              */
    AWPPC_NEED_INPUT = 1,         /* give more input (or set eof)       */
    AWPPC_DONE = 2,               /* eof was set and everything decoded */
    AWPPC_ERR_HEAP = -1,          /* heap too small                     */
    AWPPC_ERR_DECODE = -2,        /* unrecoverable stream error         */
    AWPPC_ERR_CMD = -3
};

struct AWPPCJob {
    unsigned long stack_top;      /*  0 top of a stack for the PPC code   */
    unsigned long cmd;            /*  4                                   */
    unsigned long heap;           /*  8 decoder state lives here          */
    unsigned long heap_size;      /* 12                                   */
    unsigned long in;             /* 16 new MP3 bytes                     */
    unsigned long in_len;         /* 20                                   */
    unsigned long out;            /* 24 16-bit stereo, interleaved        */
    unsigned long out_max;        /* 28 room, in stereo frames            */
    unsigned long eof;            /* 32 no more input will come           */
    /* results */
    unsigned long out_frames;     /* 36 frames written                    */
    unsigned long in_taken;       /* 40 bytes taken from 'in'             */
    unsigned long in_space;       /* 44 room for input next time          */
    unsigned long samplerate;     /* 48 of the frames just written        */
    unsigned long bitrate;        /* 52 bit/s                             */
    unsigned long channels;       /* 56                                   */
    long          status;         /* 60                                   */
    unsigned long version;        /* 64 module answers AWPPC_VERSION      */
    unsigned long heap_needed;    /* 68 set by INIT                       */
    unsigned long pad[6];         /* 72..95                               */
};

#endif
