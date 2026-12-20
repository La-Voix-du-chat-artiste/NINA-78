/* tls.c — CP-82 : TLS optionnel (NINA78_TLS=1) via OpenSSL systeme.
 * Aucune allocation directe ici (check-alloc reste vert) : OpenSSL gere
 * ses propres tampons. Les descripteurs TLS sont transparents pour
 * tcp_read/tcp_write/tcp_close/tcp_poll (table fd -> SSL*). */

#include "tls.h"

#include <errno.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>

#ifdef SP_HAVE_TLS

#include <arpa/inet.h>
#include <fcntl.h>
#include <netinet/in.h>
#include <sys/socket.h>
#include <sys/time.h>

#include <openssl/err.h>
#include <openssl/ssl.h>
#include <openssl/x509v3.h>

#define SP_TLS_MAX_CTX 16
#define SP_TLS_MAX_CONN 128
#define SP_TLS_HANDSHAKE_TIMEOUT_S 15

static char g_tls_err[256] = "TLS: aucune erreur";
static pid_t g_tls_pid = 0;

static struct {
    int used;
    SSL_CTX *ctx;
} g_ctx[SP_TLS_MAX_CTX];

static struct {
    int used;
    int fd;
    SSL *ssl;
    SSL_CTX *ctx;
    int owns_ctx;
} g_conn[SP_TLS_MAX_CONN];

static void tls_err_plain(const char *msg)
{
    snprintf(g_tls_err, sizeof(g_tls_err), "%s", msg);
}

static void tls_err_ssl(const char *prefix)
{
    unsigned long e = ERR_get_error();
    char buf[160];

    ERR_clear_error();
    if (e == 0) {
        snprintf(g_tls_err, sizeof(g_tls_err), "%s", prefix);
        return;
    }
    ERR_error_string_n(e, buf, sizeof(buf));
    snprintf(g_tls_err, sizeof(g_tls_err), "%s: %s", prefix, buf);
}

/* Un fork copie les tables : l'enfant ne doit jamais reutiliser un SSL*
 * en cours cote parent. La table des contextes serveur (certificats deja
 * charges) est volontairement conservee (l'enfant cree son propre SSL). */
static void tls_sync_fork(void)
{
    pid_t p = getpid();

    if (g_tls_pid == p) {
        return;
    }
    if (g_tls_pid != 0) {
        memset(g_conn, 0, sizeof(g_conn));
    }
    g_tls_pid = p;
}

static int conn_index(int fd)
{
    size_t i;

    for (i = 0; i < SP_TLS_MAX_CONN; i++) {
        if (g_conn[i].used && g_conn[i].fd == fd) {
            return (int)i;
        }
    }
    return -1;
}

static int conn_register(int fd, SSL *ssl, SSL_CTX *ctx, int owns_ctx)
{
    size_t i;

    for (i = 0; i < SP_TLS_MAX_CONN; i++) {
        if (!g_conn[i].used) {
            g_conn[i].used = 1;
            g_conn[i].fd = fd;
            g_conn[i].ssl = ssl;
            g_conn[i].ctx = ctx;
            g_conn[i].owns_ctx = owns_ctx;
            return 1;
        }
    }
    tls_err_plain("TLS: table des connexions pleine (max 128)");
    return 0;
}

/* Handshake bloquant avec deadline 15 s (PRD §7.1). Le fd est
 * temporairement remis en mode bloquant et borne par SO_RCVTIMEO /
 * SO_SNDTIMEO ; ses options d'origine sont restaurees apres coup. */
static int tls_do_handshake(SSL *ssl, int fd, int server)
{
    int flags = fcntl(fd, F_GETFL, 0);
    int was_nb = (flags >= 0 && (flags & O_NONBLOCK) != 0);
    struct timeval tv;
    struct timeval old_rcv;
    struct timeval old_snd;
    socklen_t rcv_len = sizeof(old_rcv);
    socklen_t snd_len = sizeof(old_snd);
    int have_rcv;
    int have_snd;
    int ret;

    if (was_nb) {
        (void)fcntl(fd, F_SETFL, flags & ~O_NONBLOCK);
    }
    have_rcv = getsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &old_rcv, &rcv_len) == 0;
    have_snd = getsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &old_snd, &snd_len) == 0;
    tv.tv_sec = SP_TLS_HANDSHAKE_TIMEOUT_S;
    tv.tv_usec = 0;
    (void)setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));
    (void)setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof(tv));
    ERR_clear_error();
    ret = server ? SSL_accept(ssl) : SSL_connect(ssl);
    {
        int saved_errno = errno;

        if (have_rcv) {
            (void)setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &old_rcv,
                             sizeof(old_rcv));
        }
        if (have_snd) {
            (void)setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &old_snd,
                             sizeof(old_snd));
        }
        if (was_nb) {
            (void)fcntl(fd, F_SETFL, flags);
        }
        errno = saved_errno;
    }
    if (ret == 1) {
        return 1;
    }
    {
        int ssl_err = SSL_get_error(ssl, ret);

        if (ssl_err == SSL_ERROR_SYSCALL &&
            (errno == EAGAIN || errno == EWOULDBLOCK)) {
            tls_err_plain("TLS: delai de handshake depasse (15 s)");
        } else if (ssl_err == SSL_ERROR_SYSCALL && errno != 0) {
            snprintf(g_tls_err, sizeof(g_tls_err),
                     "TLS: handshake interrompu (%s)", strerror(errno));
        } else if (ssl_err == SSL_ERROR_SSL) {
            tls_err_ssl("TLS: echec handshake");
        } else {
            snprintf(g_tls_err, sizeof(g_tls_err),
                     "TLS: handshake echoue (code %d)", ssl_err);
        }
    }
    return 0;
}

int sp_tls_available(void)
{
    return 1;
}

int sp_tls_server_new(const char *cert_file, const char *key_file)
{
    SSL_CTX *ctx;
    size_t i;

    tls_sync_fork();
    ERR_clear_error();
    ctx = SSL_CTX_new(TLS_server_method());
    if (ctx == NULL) {
        tls_err_ssl("TLS: SSL_CTX_new serveur");
        return -1;
    }
    if (SSL_CTX_set_min_proto_version(ctx, TLS1_2_VERSION) != 1) {
        tls_err_ssl("TLS: version minimale TLS 1.2");
        SSL_CTX_free(ctx);
        return -1;
    }
    SSL_CTX_set_options(ctx, SSL_OP_NO_COMPRESSION);
    if (SSL_CTX_use_certificate_chain_file(ctx, cert_file) != 1) {
        tls_err_ssl("TLS: certificat invalide");
        SSL_CTX_free(ctx);
        return -1;
    }
    if (SSL_CTX_use_PrivateKey_file(ctx, key_file,
                                    SSL_FILETYPE_PEM) != 1) {
        tls_err_ssl("TLS: cle privee invalide");
        SSL_CTX_free(ctx);
        return -1;
    }
    if (SSL_CTX_check_private_key(ctx) != 1) {
        tls_err_ssl("TLS: certificat et cle ne correspondent pas");
        SSL_CTX_free(ctx);
        return -1;
    }
    for (i = 0; i < SP_TLS_MAX_CTX; i++) {
        if (!g_ctx[i].used) {
            g_ctx[i].used = 1;
            g_ctx[i].ctx = ctx;
            return (int)i;
        }
    }
    SSL_CTX_free(ctx);
    tls_err_plain("TLS: table des contextes pleine (max 16)");
    return -1;
}

int sp_tls_accept(int ctx_handle, int fd)
{
    SSL_CTX *ctx;
    SSL *ssl;

    tls_sync_fork();
    if (ctx_handle < 0 || ctx_handle >= SP_TLS_MAX_CTX ||
        !g_ctx[ctx_handle].used) {
        tls_err_plain("TLS: contexte serveur invalide");
        return -1;
    }
    if (conn_index(fd) >= 0) {
        tls_err_plain("TLS: connexion deja chiffree");
        return -1;
    }
    ctx = g_ctx[ctx_handle].ctx;
    ERR_clear_error();
    ssl = SSL_new(ctx);
    if (ssl == NULL) {
        tls_err_ssl("TLS: SSL_new serveur");
        return -1;
    }
    if (SSL_set_fd(ssl, fd) != 1) {
        tls_err_ssl("TLS: SSL_set_fd serveur");
        SSL_free(ssl);
        return -1;
    }
    SSL_set_accept_state(ssl);
    if (!tls_do_handshake(ssl, fd, 1)) {
        SSL_free(ssl);
        return -1;
    }
    if (!conn_register(fd, ssl, ctx, 0)) {
        SSL_free(ssl);
        return -1;
    }
    return fd;
}

int sp_tls_client_start(int fd, const char *host, const char *ca_file)
{
    SSL_CTX *ctx;
    SSL *ssl;
    struct in_addr a4;
    struct in6_addr a6;
    long sni_ret;

    tls_sync_fork();
    if (conn_index(fd) >= 0) {
        tls_err_plain("TLS: connexion deja chiffree");
        return 0;
    }
    ERR_clear_error();
    ctx = SSL_CTX_new(TLS_client_method());
    if (ctx == NULL) {
        tls_err_ssl("TLS: SSL_CTX_new client");
        return 0;
    }
    if (SSL_CTX_set_min_proto_version(ctx, TLS1_2_VERSION) != 1) {
        tls_err_ssl("TLS: version minimale TLS 1.2");
        SSL_CTX_free(ctx);
        return 0;
    }
    SSL_CTX_set_options(ctx, SSL_OP_NO_COMPRESSION);
    SSL_CTX_set_verify(ctx, SSL_VERIFY_PEER, NULL);
    if (ca_file != NULL && ca_file[0] != '\0') {
        if (SSL_CTX_load_verify_locations(ctx, ca_file, NULL) != 1) {
            tls_err_ssl("TLS: CA invalide");
            SSL_CTX_free(ctx);
            return 0;
        }
    } else if (SSL_CTX_set_default_verify_paths(ctx) != 1) {
        tls_err_ssl("TLS: CA systeme indisponible");
        SSL_CTX_free(ctx);
        return 0;
    }
    ssl = SSL_new(ctx);
    if (ssl == NULL) {
        tls_err_ssl("TLS: SSL_new client");
        SSL_CTX_free(ctx);
        return 0;
    }
    if (SSL_set_fd(ssl, fd) != 1) {
        tls_err_ssl("TLS: SSL_set_fd client");
        SSL_free(ssl);
        SSL_CTX_free(ctx);
        return 0;
    }
    if (host != NULL && host[0] != '\0') {
        if (inet_pton(AF_INET, host, &a4) == 1 ||
            inet_pton(AF_INET6, host, &a6) == 1) {
            if (X509_VERIFY_PARAM_set1_ip_asc(SSL_get0_param(ssl), host) != 1) {
                tls_err_ssl("TLS: verification IP");
                SSL_free(ssl);
                SSL_CTX_free(ctx);
                return 0;
            }
        } else {
            sni_ret = SSL_set_tlsext_host_name(ssl, host);
            if (sni_ret != 1 || SSL_set1_host(ssl, host) != 1) {
                tls_err_ssl("TLS: verification nom serveur");
                SSL_free(ssl);
                SSL_CTX_free(ctx);
                return 0;
            }
        }
    }
    SSL_set_connect_state(ssl);
    if (!tls_do_handshake(ssl, fd, 0)) {
        SSL_free(ssl);
        SSL_CTX_free(ctx);
        return 0;
    }
    if (SSL_get_verify_result(ssl) != X509_V_OK) {
        tls_err_plain("TLS: certificat serveur non verifie");
        SSL_free(ssl);
        SSL_CTX_free(ctx);
        return 0;
    }
    if (!conn_register(fd, ssl, ctx, 1)) {
        SSL_free(ssl);
        SSL_CTX_free(ctx);
        return 0;
    }
    return 1;
}

int sp_tls_is_active(int fd)
{
    tls_sync_fork();
    return conn_index(fd) >= 0;
}

int sp_tls_pending(int fd)
{
    int idx;

    tls_sync_fork();
    idx = conn_index(fd);
    if (idx < 0) {
        return 0;
    }
    return SSL_pending(g_conn[idx].ssl);
}

ssize_t sp_tls_read(int fd, void *buf, size_t max)
{
    int idx;
    int r;
    int ssl_err;

    tls_sync_fork();
    idx = conn_index(fd);
    if (idx < 0) {
        errno = EBADF;
        tls_err_plain("TLS: descripteur non chiffre");
        return -1;
    }
    ERR_clear_error();
    r = SSL_read(g_conn[idx].ssl, buf, (int)max);
    if (r > 0) {
        return (ssize_t)r;
    }
    ssl_err = SSL_get_error(g_conn[idx].ssl, r);
    if (ssl_err == SSL_ERROR_ZERO_RETURN) {
        return 0;
    }
    if (ssl_err == SSL_ERROR_WANT_READ || ssl_err == SSL_ERROR_WANT_WRITE) {
        errno = EAGAIN;
        return -1;
    }
    if (ssl_err == SSL_ERROR_SYSCALL) {
        if (errno == 0 || errno == ECONNRESET || errno == EPIPE) {
            return 0;
        }
        if (errno == EAGAIN || errno == EWOULDBLOCK) {
            return -1;
        }
        snprintf(g_tls_err, sizeof(g_tls_err), "TLS: read() a echoue (%s)",
                 strerror(errno));
        return -1;
    }
    tls_err_ssl("TLS: echec lecture");
    errno = EIO;
    return -1;
}

ssize_t sp_tls_write(int fd, const void *buf, size_t len)
{
    int idx;
    int r;
    int ssl_err;

    tls_sync_fork();
    idx = conn_index(fd);
    if (idx < 0) {
        errno = EBADF;
        tls_err_plain("TLS: descripteur non chiffre");
        return -1;
    }
    ERR_clear_error();
    r = SSL_write(g_conn[idx].ssl, buf, (int)len);
    if (r > 0) {
        return (ssize_t)r;
    }
    ssl_err = SSL_get_error(g_conn[idx].ssl, r);
    if (ssl_err == SSL_ERROR_WANT_READ || ssl_err == SSL_ERROR_WANT_WRITE) {
        errno = EAGAIN;
        return -1;
    }
    if (ssl_err == SSL_ERROR_SYSCALL &&
        (errno == ECONNRESET || errno == EPIPE)) {
        errno = ECONNRESET;
        return -1;
    }
    if (ssl_err == SSL_ERROR_SYSCALL && errno != 0) {
        snprintf(g_tls_err, sizeof(g_tls_err), "TLS: write() a echoue (%s)",
                 strerror(errno));
        return -1;
    }
    tls_err_ssl("TLS: echec ecriture");
    errno = EIO;
    return -1;
}

void sp_tls_close(int fd)
{
    int idx;

    tls_sync_fork();
    idx = conn_index(fd);
    if (idx < 0) {
        return;
    }
    ERR_clear_error();
    (void)SSL_shutdown(g_conn[idx].ssl);
    SSL_free(g_conn[idx].ssl);
    if (g_conn[idx].owns_ctx && g_conn[idx].ctx != NULL) {
        SSL_CTX_free(g_conn[idx].ctx);
    }
    memset(&g_conn[idx], 0, sizeof(g_conn[idx]));
}

const char *sp_tls_last_error(void)
{
    return g_tls_err;
}

#else /* !SP_HAVE_TLS */

static char g_tls_err[256] = "TLS: binaire compile sans TLS (make NINA78_TLS=1)";

int sp_tls_available(void)
{
    return 0;
}

int sp_tls_server_new(const char *cert_file, const char *key_file)
{
    (void)cert_file;
    (void)key_file;
    return -1;
}

int sp_tls_accept(int ctx_handle, int fd)
{
    (void)ctx_handle;
    (void)fd;
    return -1;
}

int sp_tls_client_start(int fd, const char *host, const char *ca_file)
{
    (void)fd;
    (void)host;
    (void)ca_file;
    return 0;
}

int sp_tls_is_active(int fd)
{
    (void)fd;
    return 0;
}

int sp_tls_pending(int fd)
{
    (void)fd;
    return 0;
}

ssize_t sp_tls_read(int fd, void *buf, size_t max)
{
    (void)fd;
    (void)buf;
    (void)max;
    errno = ENOSYS;
    return -1;
}

ssize_t sp_tls_write(int fd, const void *buf, size_t len)
{
    (void)fd;
    (void)buf;
    (void)len;
    errno = ENOSYS;
    return -1;
}

void sp_tls_close(int fd)
{
    (void)fd;
}

const char *sp_tls_last_error(void)
{
    return g_tls_err;
}

#endif
