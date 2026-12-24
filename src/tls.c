/*
 * AmiWave - https:// through AmiSSL
 *
 * Built against the AmiSSL 5 SDK and asking for the OpenSSL 3 interface
 * (AMISSL_V3xx), so any AmiSSL from 5.1 on works, AmiSSL 6 included.
 * AmiSSL belongs to the task that opens it, like bsdsocket.library: the
 * player process opens it the first time it meets an https:// address.
 *
 * Certificates are not checked: a radio stream isn't secret, and many
 * Amigas have no up-to-date certificate store.
 */
#include "platform.h"
#include <exec/types.h>
#include "tls.h"

#ifdef AW_HAVE_AMISSL

#include <proto/exec.h>
#include <errno.h>
#if __has_include(<proto/bsdsocket.h>)
#include <proto/bsdsocket.h>
#else
#include <proto/socket.h>
#endif
#include <proto/amisslmaster.h>
#include <proto/amissl.h>
#include <libraries/amisslmaster.h>
#include <libraries/amissl.h>
#include <amissl/amissl.h>
#include <openssl/ssl.h>
#include <utility/tagitem.h>
#include <string.h>
#include "shared.h"

struct Library *AmiSSLMasterBase = NULL, *AmiSSLBase = NULL, *AmiSSLExtBase = NULL;
#ifdef __amigaos4__
struct AmiSSLMasterIFace *IAmiSSLMaster = NULL;
struct AmiSSLIFace *IAmiSSL = NULL;
#endif

static SSL_CTX *ctx;
static int opened;          /* OpenAmiSSL worked */

static void undo(void)
{
    if (ctx) { SSL_CTX_free(ctx); ctx = NULL; }
    if (opened) { CloseAmiSSL(); opened = 0; }
#ifdef __amigaos4__
    if (IAmiSSLMaster) { DropInterface((struct Interface *)IAmiSSLMaster); IAmiSSLMaster = NULL; }
#endif
    if (AmiSSLMasterBase) { CloseLibrary(AmiSSLMasterBase); AmiSSLMasterBase = NULL; }
    AmiSSLBase = AmiSSLExtBase = NULL;
}

int tls_init(char *err, int errsize)
{
    if (ctx) return 1;
    AmiSSLMasterBase = OpenLibrary((STRPTR)"amisslmaster.library", AMISSLMASTER_MIN_VERSION);
    if (!AmiSSLMasterBase) {
        aw_strlcpy(err, "https:// needs AmiSSL 5 or 6 (aminet)", errsize);
        return 0;
    }
#ifdef __amigaos4__
    IAmiSSLMaster = (struct AmiSSLMasterIFace *)GetInterface(AmiSSLMasterBase, "main", 1, NULL);
    if (!IAmiSSLMaster) { undo(); aw_strlcpy(err, "AmiSSL has no interface", errsize); return 0; }
#endif
    if (OpenAmiSSLTags(AMISSL_V3xx,
                       AmiSSL_UsesOpenSSLStructs, FALSE,
#ifdef __amigaos4__
                       AmiSSL_GetIAmiSSL, &IAmiSSL,
                       AmiSSL_ISocket, ISocket,
#else
                       AmiSSL_GetAmiSSLBase, (ULONG)&AmiSSLBase,
                       AmiSSL_GetAmiSSLExtBase, (ULONG)&AmiSSLExtBase,
                       AmiSSL_SocketBase, (ULONG)SocketBase,
#endif
                       AmiSSL_ErrNoPtr, (aw_uptr)&errno,
                       TAG_DONE) != 0) {
        undo();
        aw_strlcpy(err, "https:// needs AmiSSL 5.1 or newer", errsize);
        return 0;
    }
    opened = 1;
    ctx = SSL_CTX_new(TLS_client_method());
    if (!ctx) { undo(); aw_strlcpy(err, "AmiSSL couldn't start", errsize); return 0; }
    SSL_CTX_set_verify(ctx, SSL_VERIFY_NONE, NULL);
    return 1;
}

void tls_cleanup(void)
{
    undo();
}

APTR tls_new(LONG sock, const char *host)
{
    SSL *s;
    if (!ctx) return NULL;
    s = SSL_new(ctx);
    if (!s) return NULL;
    SSL_set_fd(s, (int)sock);
    SSL_set_tlsext_host_name(s, (char *)host);     /* servers sharing one address need it */
    SSL_set_connect_state(s);
    return s;
}

int tls_handshake(APTR ssl)
{
    int r = SSL_connect((SSL *)ssl), e;
    if (r == 1) return 1;
    e = SSL_get_error((SSL *)ssl, r);
    if (e == SSL_ERROR_WANT_READ) return 0;
    if (e == SSL_ERROR_WANT_WRITE) return 2;
    return -1;
}

LONG tls_read(APTR ssl, void *buf, LONG len)
{
    int r = SSL_read((SSL *)ssl, buf, (int)len), e;
    if (r > 0) return r;
    e = SSL_get_error((SSL *)ssl, r);
    if (e == SSL_ERROR_WANT_READ || e == SSL_ERROR_WANT_WRITE) return -1;
    if (e == SSL_ERROR_ZERO_RETURN) return 0;
    if (e == SSL_ERROR_SYSCALL && r == 0) return 0;     /* closed without a goodbye */
    return -2;
}

LONG tls_write(APTR ssl, const void *buf, LONG len)
{
    int r = SSL_write((SSL *)ssl, buf, (int)len), e;
    if (r > 0) return r;
    e = SSL_get_error((SSL *)ssl, r);
    if (e == SSL_ERROR_WANT_READ || e == SSL_ERROR_WANT_WRITE) return -1;
    return -2;
}

LONG tls_pending(APTR ssl)
{
    return ssl ? SSL_pending((SSL *)ssl) : 0;
}

void tls_free(APTR ssl)
{
    if (!ssl) return;
    SSL_shutdown((SSL *)ssl);       /* one try; the socket closes anyway */
    SSL_free((SSL *)ssl);
}

#else   /* no AmiSSL in this build */

#include "shared.h"
int  tls_init(char *err, int errsize) { aw_strlcpy(err, "https:// isn't available in this build", errsize); return 0; }
void tls_cleanup(void) {}
APTR tls_new(LONG sock, const char *host) { (void)sock; (void)host; return NULL; }
int  tls_handshake(APTR ssl) { (void)ssl; return -1; }
LONG tls_read(APTR ssl, void *buf, LONG len) { (void)ssl; (void)buf; (void)len; return -2; }
LONG tls_write(APTR ssl, const void *buf, LONG len) { (void)ssl; (void)buf; (void)len; return -2; }
LONG tls_pending(APTR ssl) { (void)ssl; return 0; }
void tls_free(APTR ssl) { (void)ssl; }

#endif
