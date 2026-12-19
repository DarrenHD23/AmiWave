/*
 * AmiWave - input sources: local files and HTTP / Shoutcast / Icecast streams
 */
#ifndef AW_SOURCE_H
#define AW_SOURCE_H

#include <exec/types.h>
#include <dos/dos.h>

#define SRC_EOF    0
#define SRC_ERR   (-1)
#define SRC_INTR  (-2)

struct Source {
    int   is_net;
    BPTR  fh;
    LONG  sock;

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
    int   info_changed;
    ULONG bitrate;           /* from icy-br, 0 if unknown */

    char  error[128];
};

/* Opens a file or an http:// URL. sigmask: signals that abort waiting.
   Returns 0 on success, SRC_INTR if interrupted, SRC_ERR (see s->error). */
int  src_open(struct Source *s, const char *location, ULONG sigmask);

/* Reads up to len bytes. Blocks (network) until data, EOF, error or one
   of sigmask arrives. Returns >0, SRC_EOF, SRC_ERR or SRC_INTR. */
LONG src_read(struct Source *s, UBYTE *buf, LONG len, ULONG sigmask);

/* Network only: wait up to 1 s for more data to fill the buffer.
   Returns bytes buffered (check s->eof), SRC_ERR or SRC_INTR. */
LONG src_prefill(struct Source *s, ULONG sigmask);

LONG src_buffered(struct Source *s);
void src_close(struct Source *s);

/* call once in the process that uses the network, before/after use */
void src_net_cleanup(void);

/* filename part of a location, for display */
const char *src_display_name(const char *location);

#endif
