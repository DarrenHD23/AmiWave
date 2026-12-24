/*
 * AmiWave - the compressed data for the ZZ9000's decoders (portable C).
 *
 * Sits between a Source and the card: tells MP3, FLAC and Ogg Vorbis
 * apart, knows the length of FLAC and Ogg files, and makes seeking in them
 * possible. The card decodes one Ogg stream per session, so a chained Ogg
 * (radio starts a new one with every song) is handed over link by link.
 */
#ifndef AW_CARDIN_H
#define AW_CARDIN_H

#include "source.h"

#define CARDIN_NEWLINK (-4)     /* this Ogg stream is over, another follows */

struct CardIn {
    struct Source *src;
    int   codec;                /* ZZ9K_CODEC_* */
    int   seekable;             /* FLAC and Vorbis; MP3 files use the Source's */
    ULONG duration_ms;
    ULONG rate;
    int   bits;                 /* FLAC: bits per sample */

    /* bytes to hand over before the source's own (what was read to look at
       it; after a seek in a FLAC file, a header for the rest of it) */
    UBYTE head[42];
    LONG  headlen, headpos;

    LONG  pos;                  /* file offset of the source's next byte */

    /* FLAC */
    LONG  audio_off;            /* the first frame */
    unsigned long long total;   /* samples */

    /* Ogg: one page at a time */
    UBYTE *page;
    LONG  plen, pout;
    LONG  more, moreat;         /* bytes behind the page, already read */
    int   ready;                /* page is complete and being handed over */
    int   held;                 /* page starts the next link */
    int   newlink;              /* CARDIN_NEWLINK still to be reported */
    int   links;                /* Vorbis streams seen */
    int   inlink;
    ULONG serial, pageno;
    int   packets;              /* header packets handed over (3 in all) */
    LONG  jump;                 /* after the headers go on here; -1: don't */
    int   renum;
};

/* Looks at the start of an opened source. 1, or SRC_ERR / SRC_INTR. */
int  cardin_open(struct CardIn *in, struct Source *src, ULONG sigmask);
void cardin_close(struct CardIn *in);

/* The next bytes for the card. >0, SRC_EOF, SRC_ERR, SRC_INTR,
   CARDIN_NEWLINK, or SRC_WAIT when there is nothing yet and wait is 0. */
LONG cardin_read(struct CardIn *in, UBYTE *buf, LONG len, ULONG sigmask, int wait);

/* FLAC and Vorbis files: goes to permille/1000, for a new decoder session.
   Returns the position it really found, in ms. */
ULONG cardin_seek(struct CardIn *in, int permille);

/* MP3: the source itself was moved */
void cardin_moved(struct CardIn *in);

#endif
