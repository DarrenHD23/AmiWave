/*
 * AmiWave - https:// through AmiSSL
 *
 * Built against the AmiSSL 5 SDK and asking for the OpenSSL 3 interface
 * (AMISSL_V3xx), so any AmiSSL from 5.1 on works, AmiSSL 6 included.
 * AmiSSL belongs to the task that opens it, like bsdsocket.library: the
 * player process opens it the first time it meets an https:// address.
 *
 * MorphOS (3.20 on) has OpenSSL as a system library of its own,
 * openssl4.library, built from the MorphOS SDK's headers. It opens its own
 * bsdsocket.library, so AmiWave hands it the data through a small BIO that
 * reads and writes the player's socket.
 *
 * Certificates are not checked: a radio stream isn't secret, and many
 * Amigas have no up-to-date certificate store.
 */
#include "platform.h"
#include <exec/types.h>
#include "tls.h"

#if defined(AW_HAVE_AMISSL) || defined(AW_HAVE_MOSSL)

#include <proto/exec.h>
#include <errno.h>
#if __has_include(<proto/bsdsocket.h>)
#include <proto/bsdsocket.h>
#else
#include <proto/socket.h>
#endif
#ifdef AW_HAVE_AMISSL
#include <proto/amisslmaster.h>
#include <proto/amissl.h>
#include <libraries/amisslmaster.h>
#include <libraries/amissl.h>
#include <amissl/amissl.h>
#endif
#include <openssl/ssl.h>
#include <openssl/bio.h>
#include <utility/tagitem.h>
#include <exec/memory.h>
#include <string.h>
#include <sys/socket.h>
#include "shared.h"

#ifdef AW_HAVE_AMISSL
struct Library *AmiSSLMasterBase = NULL, *AmiSSLBase = NULL, *AmiSSLExtBase = NULL;
#ifdef __amigaos4__
struct AmiSSLMasterIFace *IAmiSSLMaster = NULL;
struct AmiSSLIFace *IAmiSSL = NULL;
#endif
#else
/* MorphOS: the SDK's stubs ask for the library base through this */
struct Library *OpenSSL4Base = NULL;
struct Library *_fetch_OpenSSL4Base(void) { return OpenSSL4Base; }

/* the player's socket, for OpenSSL: it has a bsdsocket.library of its own */
static BIO_METHOD *sock_meth;

static int sk_read(BIO *b, char *buf, int len)
{
    LONG r = recv((LONG)(aw_uptr)BIO_get_data(b), buf, len, 0);
    BIO_clear_retry_flags(b);
    if (r < 0) {
        LONG e = Errno();
        if (e == EWOULDBLOCK || e == EAGAIN || e == EINTR) BIO_set_retry_read(b);
        return -1;
    }
    return (int)r;
}

static int sk_write(BIO *b, const char *buf, int len)
{
    LONG r = send((LONG)(aw_uptr)BIO_get_data(b), (APTR)buf, len, 0);
    BIO_clear_retry_flags(b);
    if (r < 0) {
        LONG e = Errno();
        if (e == EWOULDBLOCK || e == EAGAIN || e == EINTR) BIO_set_retry_write(b);
        return -1;
    }
    return (int)r;
}

static long sk_ctrl(BIO *b, int cmd, long num, void *ptr)
{
    (void)b; (void)num; (void)ptr;
    return cmd == BIO_CTRL_FLUSH ? 1 : 0;
}

static int sk_create(BIO *b) { BIO_set_init(b, 1); return 1; }
#endif

static SSL_CTX *ctx;
static int opened;          /* OpenAmiSSL worked */

/* a connection, and the host it goes to (for resuming its session) */
struct Conn { SSL *s; char host[128]; };

/* the last few servers' sessions: a resumed handshake skips the slow key
   exchange, which on a 68k is most of the wait */
#define NSESS 6
static struct { char host[128]; SSL_SESSION *sess; } cache[NSESS];
static int cache_next;

static void cache_put(const char *host, SSL_SESSION *sess)
{
    int i;
    for (i = 0; i < NSESS; i++)
        if (cache[i].sess && !strcmp(cache[i].host, host)) break;
    if (i == NSESS) { i = cache_next; cache_next = (cache_next + 1) % NSESS; }
    if (cache[i].sess) SSL_SESSION_free(cache[i].sess);
    aw_strlcpy(cache[i].host, host, sizeof(cache[i].host));
    cache[i].sess = sess;
}

static SSL_SESSION *cache_get(const char *host)
{
    int i;
    for (i = 0; i < NSESS; i++)
        if (cache[i].sess && !strcmp(cache[i].host, host)) return cache[i].sess;
    return NULL;
}

static void undo(void)
{
    int i;
    for (i = 0; i < NSESS; i++)
        if (cache[i].sess) { SSL_SESSION_free(cache[i].sess); cache[i].sess = NULL; }
    if (ctx) { SSL_CTX_free(ctx); ctx = NULL; }
#ifdef AW_HAVE_MOSSL
    if (sock_meth) { BIO_meth_free(sock_meth); sock_meth = NULL; }
    if (OpenSSL4Base) { CloseLibrary(OpenSSL4Base); OpenSSL4Base = NULL; }
    opened = 0;
#else
    if (opened) { CloseAmiSSL(); opened = 0; }
#ifdef __amigaos4__
    if (IAmiSSLMaster) { DropInterface((struct Interface *)IAmiSSLMaster); IAmiSSLMaster = NULL; }
#endif
    if (AmiSSLMasterBase) { CloseLibrary(AmiSSLMasterBase); AmiSSLMasterBase = NULL; }
    AmiSSLBase = AmiSSLExtBase = NULL;
#endif
}

int tls_init(char *err, int errsize)
{
    if (ctx) return 1;
#ifdef AW_HAVE_MOSSL
    OpenSSL4Base = OpenLibrary((STRPTR)"openssl4.library", 0);
    if (!OpenSSL4Base) {
        aw_strlcpy(err, "https:// needs MorphOS 3.20 (openssl4.library)", errsize);
        return 0;
    }
    OPENSSL_init_ssl(OPENSSL_INIT_NO_LOAD_CONFIG, NULL);
    sock_meth = BIO_meth_new(BIO_get_new_index() | BIO_TYPE_SOURCE_SINK, "AmiWave socket");
    if (!sock_meth) { undo(); aw_strlcpy(err, "OpenSSL couldn't start", errsize); return 0; }
    BIO_meth_set_read(sock_meth, sk_read);
    BIO_meth_set_write(sock_meth, sk_write);
    BIO_meth_set_ctrl(sock_meth, sk_ctrl);
    BIO_meth_set_create(sock_meth, sk_create);
    opened = 1;
#else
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
#endif
    ctx = SSL_CTX_new(TLS_client_method());
    if (!ctx) { undo(); aw_strlcpy(err, "AmiSSL couldn't start", errsize); return 0; }
    SSL_CTX_set_verify(ctx, SSL_VERIFY_NONE, NULL);
    /* What a 68k can do quickly: plain X25519 (OpenSSL 3.5+ would offer the
       far heavier post-quantum X25519MLKEM768 first) and ChaCha20, which
       needs no AES hardware. Servers that want something else still get it. */
    SSL_CTX_set1_groups_list(ctx, "X25519:P-256:P-384");
    SSL_CTX_set_ciphersuites(ctx, "TLS_CHACHA20_POLY1305_SHA256:TLS_AES_128_GCM_SHA256:TLS_AES_256_GCM_SHA384");
    SSL_CTX_set_cipher_list(ctx, "ECDHE-ECDSA-CHACHA20-POLY1305:ECDHE-RSA-CHACHA20-POLY1305:"
                                 "ECDHE-ECDSA-AES128-GCM-SHA256:ECDHE-RSA-AES128-GCM-SHA256:"
                                 "ECDHE-RSA-AES128-SHA:AES128-GCM-SHA256:AES128-SHA");
    SSL_CTX_set_session_cache_mode(ctx, SSL_SESS_CACHE_CLIENT);
    return 1;
}

void tls_cleanup(void)
{
    undo();
}

APTR tls_new(LONG sock, const char *host)
{
    struct Conn *c;
    SSL_SESSION *old;
    if (!ctx) return NULL;
    c = AllocVec(sizeof(*c), MEMF_PUBLIC | MEMF_CLEAR);
    if (!c) return NULL;
    c->s = SSL_new(ctx);
    if (!c->s) { FreeVec(c); return NULL; }
    aw_strlcpy(c->host, host, sizeof(c->host));
#ifdef AW_HAVE_MOSSL
    {
        BIO *bio = BIO_new(sock_meth);
        if (!bio) { SSL_free(c->s); FreeVec(c); return NULL; }
        BIO_set_data(bio, (void *)(aw_uptr)sock);
        SSL_set_bio(c->s, bio, bio);
    }
#else
    SSL_set_fd(c->s, (int)sock);
#endif
    SSL_set_tlsext_host_name(c->s, (char *)host);  /* servers sharing one address need it */
    old = cache_get(host);
    if (old) SSL_set_session(c->s, old);
    SSL_set_connect_state(c->s);
    return c;
}

#define S(x) (((struct Conn *)(x))->s)

int tls_handshake(APTR ssl)
{
    int r = SSL_connect(S(ssl)), e;
    if (r == 1) return 1;
    e = SSL_get_error(S(ssl), r);
    if (e == SSL_ERROR_WANT_READ) return 0;
    if (e == SSL_ERROR_WANT_WRITE) return 2;
    return -1;
}

LONG tls_read(APTR ssl, void *buf, LONG len)
{
    int r = SSL_read(S(ssl), buf, (int)len), e;
    if (r > 0) return r;
    e = SSL_get_error(S(ssl), r);
    if (e == SSL_ERROR_WANT_READ || e == SSL_ERROR_WANT_WRITE) return -1;
    if (e == SSL_ERROR_ZERO_RETURN) return 0;
    if (e == SSL_ERROR_SYSCALL && r == 0) return 0;     /* closed without a goodbye */
    return -2;
}

LONG tls_write(APTR ssl, const void *buf, LONG len)
{
    int r = SSL_write(S(ssl), buf, (int)len), e;
    if (r > 0) return r;
    e = SSL_get_error(S(ssl), r);
    if (e == SSL_ERROR_WANT_READ || e == SSL_ERROR_WANT_WRITE) return -1;
    return -2;
}

LONG tls_pending(APTR ssl)
{
    return ssl ? SSL_pending(S(ssl)) : 0;
}

void tls_free(APTR ssl)
{
    struct Conn *c = ssl;
    SSL_SESSION *sess;
    if (!c) return;
    /* keep the session for next time (TLS 1.3 sends it after the handshake) */
    sess = SSL_get1_session(c->s);
    if (sess) {
        if (SSL_SESSION_is_resumable(sess)) cache_put(c->host, sess);
        else SSL_SESSION_free(sess);
    }
    SSL_shutdown(c->s);             /* one try; the socket closes anyway */
    SSL_free(c->s);
    FreeVec(c);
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
