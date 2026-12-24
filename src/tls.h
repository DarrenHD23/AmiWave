/*
 * AmiWave - https:// through AmiSSL (68k and AmigaOS 4 builds)
 */
#ifndef AW_TLS_H
#define AW_TLS_H

#include <exec/types.h>

/* In the task that owns SocketBase (the player). 1 ready, 0 not (err set). */
int  tls_init(char *err, int errsize);
void tls_cleanup(void);            /* before SocketBase closes */

APTR tls_new(LONG sock, const char *host);
/* 1 done, 0 wants to read, 2 wants to write, -1 failed */
int  tls_handshake(APTR ssl);
/* >0 bytes, 0 closed, -1 try again later, -2 error */
LONG tls_read(APTR ssl, void *buf, LONG len);
LONG tls_write(APTR ssl, const void *buf, LONG len);
LONG tls_pending(APTR ssl);
void tls_free(APTR ssl);

#endif
