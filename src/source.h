/*
 * AmiWave - input sources: local files and HTTP / Shoutcast / Icecast streams
 */
#ifndef AW_SOURCE_H
#define AW_SOURCE_H

#include <exec/types.h>
#include <dos/dos.h>
#include <dos/dosextens.h>
#include "mp3info.h"

#define SRC_EOF    0
#define SRC_ERR   (-1)
#define SRC_INTR  (-2)
#define SRC_WAIT  (-3)          /* src_poll: nothing yet */

struct Source {
    int   is_net;
    BPTR  fh;
    LONG  sock;
    APTR  ssl;               /* https: the AmiSSL connection, else NULL */

    /* network ring buffer (audio bytes, metadata already removed) */
    UBYTE *ring;
    LONG  rsize, rhead, rtail, rcount;
    int   eof;

    /* ICY metadata */
    LONG  metaint;
    LONG  metaleft;
    int   metastate;
    LONG  metalen, metapos;
    char  metabuf[4096 + 16];

    /* what we know about the track / station */
    char  station[128];
    char  title[128];
    char  artist[128];
    char  title_w[128];     /* the same, with Cyrillic kept (fontdata.h's AW_WIDE) */
    char  artist_w[128];
    int   info_changed;
    ULONG bitrate;           /* from icy-br, 0 if unknown */

    /* local files: length and seeking */
    LONG  audio_start, audio_end;
    struct Mp3Info mi;
    int   seekable;

    /* local files: src_poll's read under way (68k) */
    UBYTE *abuf;
    LONG  alen, apos;
    struct DosPacket *apkt;
    struct MsgPort *aport;
    int   apending, async_off;

    char  error[128];
};

/* Opens a file or an http:// URL. sigmask: signals that abort waiting.
   Returns 0 on success, SRC_INTR if interrupted, SRC_ERR (see s->error). */
int  src_open(struct Source *s, const char *location, ULONG sigmask);

/* Reads up to len bytes. Blocks (network) until data, EOF, error or one
   of sigmask arrives. Returns >0, SRC_EOF, SRC_ERR or SRC_INTR. */
LONG src_read(struct Source *s, UBYTE *buf, LONG len, ULONG sigmask);

/* Like src_read, but the disk or the network works on while the caller does
   something else: with wait 0 it returns SRC_WAIT when nothing is there yet. */
LONG src_poll(struct Source *s, UBYTE *buf, LONG len, ULONG sigmask, int wait);

/* Network only: wait up to 1 s for more data to fill the buffer.
   Returns bytes buffered (check s->eof), SRC_ERR or SRC_INTR. */
LONG src_prefill(struct Source *s, ULONG sigmask);

LONG src_pump(struct Source *s);   /* bytes, or SRC_ERR / SRC_EOF */
extern int src_rcvbuf_kb;         /* the TCP receive window asked for, in KB */
LONG src_buffered(struct Source *s);

/* files: jump to permille/1000 of the track. Returns 0 or SRC_ERR. */
int  src_seek(struct Source *s, int permille);
/* files: jump to a file offset. Returns 0 or SRC_ERR. */
int  src_seek_to(struct Source *s, LONG off);
void src_close(struct Source *s);

/* set while a decoder for FLAC and Ogg Vorbis is in use (the ZZ9000) */
extern int src_other_codecs;

/* called with a short note while a connection is being set up */
extern void (*src_progress)(const char *what);

/* call once in the process that uses the network, before/after use */
void src_net_cleanup(void);

/* filename part of a location, for display */
const char *src_display_name(const char *location);

#endif
