/*
 * AmiWave - the smooth renderer as a native ARM app on the ZZ9000 (AAR).
 *
 * The app shares two blocks of card memory with AmiWave. The 68k writes the
 * frame's state into the first (big-endian, its own struct layout) and sends
 * DRAW; the ARM draws, converts the box around what changed into the screen's
 * pixel format in the second and answers DONE; the 68k has the card copy it
 * into the screen. The card only copies from the start of a block, so the box
 * begins there, its rows packed. Messages are 32 bytes: a 4-letter tag, then
 * big-endian 32-bit values.
 */
#ifndef AW_AWARM_H
#define AW_AWARM_H

#define AWA_MAX_MIB     16              /* the pixel block, at most            */
#define AWA_STATE_OFF   0x0000          /* header, then the parts below        */
#define AWA_HQ_OFF      0x0400          /* struct HQState as the 68k has it    */
#define AWA_VIZ_OFF     0x1000          /* struct Viz                           */
#define AWA_ARR_OFF     0x2000          /* lit[64], peakrow[64] ints, scope[256] shorts */
#define AWA_TXT_OFF     0x2600          /* title, artist, status, perf: 256 each */
#define AWA_COL_OFF     0x2a00          /* grad[15], peak[3], bg[9] bytes      */
#define AWA_STATE_BYTES 0x10000         /* the first block                     */
#define AWA_MAX_RECTS   48

/* header words (big-endian) */
enum {
    AWA_H_MAGIC = 0,        /* 'AWAR'                                         */
    AWA_H_SEQ,              /* 68k: frame number                              */
    AWA_H_DONE,             /* ARM: the last frame drawn                      */
    AWA_H_STATUS,           /* ARM: 0 fine, 1 layout differs, 2 no memory, 3 too big */
    AWA_H_W, AWA_H_H,       /* 68k: window size                               */
    AWA_H_PIXFMT,           /* 68k: CyberGraphX pixel format of the screen    */
    AWA_H_BPP,
    AWA_H_PITCH,            /* ARM: bytes per row of the box                  */
    AWA_H_HQ_SIZE, AWA_H_HQ_NRECTS, AWA_H_HQ_TITLE,   /* 68k layout checks   */
    AWA_H_VIZ_SIZE, AWA_H_VIZ_HIST, AWA_H_VIZ_BANDS,
    AWA_H_HAS,              /* 68k: bit 0 lit, 1 peakrow, 2 scope, 3 viz, 4 title, 5 artist, 6 status, 7 perf */
    AWA_H_BOX, AWA_H_BOX2,  /* ARM: x, y, w, h of the pixels, as 16-bit pairs */
    AWA_H_NRECTS,           /* ARM: what changed inside the box               */
    AWA_H_RECTS             /* ARM: x, y, w, h as 16-bit pairs (2 words each) */
};

/* ARM Fractal (ARMFractal.arm): the same blocks and messages, but from
   AWA_HQ_OFF on these words (big-endian) in place of the renderer's state */
#define AWF_VERSION 1
enum { AWF_MAGIC = 0, AWF_TYPE, AWF_GW, AWF_GH, AWF_TURNS, AWF_SYM, AWF_JOB = 8, AWF_LUT = 32, AWF_WORDS = 32 + 1024 };

#define AWA_TAG(a, b, c, d) (((unsigned long)(a) << 24) | ((unsigned long)(b) << 16) | ((c) << 8) | (d))
#define AWA_HELO AWA_TAG('H', 'E', 'L', 'O')   /* ARM: haddr, bytes (0: no memory) */
#define AWA_SIZE AWA_TAG('S', 'I', 'Z', 'E')   /* 68k: bytes for the pixels; it has let go of the old ones. Answer: HELO */
#define AWA_DRAW AWA_TAG('D', 'R', 'A', 'W')   /* 68k: seq                 */
#define AWA_DONE AWA_TAG('D', 'O', 'N', 'E')   /* ARM: seq, status         */
#define AWA_QUIT AWA_TAG('Q', 'U', 'I', 'T')

#endif
