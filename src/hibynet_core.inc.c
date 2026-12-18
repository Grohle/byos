/* hibynet_core.inc.c - the HTTPS client core of hibynet: HTTP/1.1 over plain TCP or TLS 1.2
 * (mbedTLS 2.28, roots loaded on demand from cacert.pem), URLs, redirects, Range, the in-memory
 * sink and the HIBYNET_* environment. It knows no service.
 *
 * Included by src/hibynet.c (the firmware's network helper) and by the backend programs of app
 * packages that need HTTPS (docs/APP_FORMAT.md, "Service providers"); both are built from this
 * one file. The including file may define NET_LOGNAME (prefix of the stderr messages) first. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <stdint.h>
#include <stdarg.h>
#include <errno.h>
#include <time.h>
#include <unistd.h>
#include <fcntl.h>
#include <poll.h>
#include <signal.h>
#include <netdb.h>
#include <sys/types.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <netinet/in.h>
#include <netinet/tcp.h>

#include "mbedtls/ssl.h"
#include "mbedtls/entropy.h"
#include "mbedtls/ctr_drbg.h"
#include "mbedtls/x509_crt.h"
#include "mbedtls/base64.h"
#include "mbedtls/net_sockets.h"
#include "mbedtls/error.h"
#include "mbedtls/platform.h"

#define UA "ByOS/0.6 (https://github.com/Grohle/hibyos)"
static const char *g_ua = UA;     /* HIBYNET_UA lo cambia (la radio se identifica ante su directorio) */
#define NET_TIMEOUT 15.0          /* s por llamada de red */

enum { E_OK = 0, E_NONE = 1, E_NET = 2, E_USAGE = 3, E_IO = 4, E_NOTCOVER = 5 };   /* 5: cover-get, the image is a strip (> 2:1), not a cover */

#ifndef NET_LOGNAME
#define NET_LOGNAME "hibynet"
#endif
static int g_verbose;
static double g_deadline;   /* reloj monotonic; 0 = sin limite */
static int g_idle;          /* 1: el plazo se renueva con cada lectura (descargas) */
static char g_ca[1024];

static void logf_(const char *fmt, ...) {
    va_list ap; va_start(ap, fmt);
    fputs(NET_LOGNAME ": ", stderr); vfprintf(stderr, fmt, ap); fputc('\n', stderr);
    va_end(ap);
}
#define vlog(...) do { if (g_verbose) logf_(__VA_ARGS__); } while (0)

static double now_s(void) {
    struct timespec ts; clock_gettime(CLOCK_MONOTONIC, &ts);
    return ts.tv_sec + ts.tv_nsec / 1e9;
}
static double g_timeout = NET_TIMEOUT;   /* HIBYNET_TIMEOUT=s: servidores lentos (Gutendex tarda > 1 min sin cache) */
static void deadline_reset(void) { g_deadline = now_s() + g_timeout; }

/* ====================================================================== TLS */
static mbedtls_entropy_context g_ent;
static mbedtls_ctr_drbg_context g_drbg;
static mbedtls_ssl_config g_conf;
static int g_tls_ready;
static int g_clock_bogus;

/* Busca en cacert.pem las raices cuyo subject == issuer del certificado hijo.
 * Solo se decodifican/parsean candidatos: RSS minimo aunque el bundle sea completo. */
static int ca_cb(void *ctx, mbedtls_x509_crt const *child, mbedtls_x509_crt **cands) {
    (void)ctx;
    *cands = NULL;
    FILE *f = fopen(g_ca, "r");
    if (!f) { logf_("no se puede abrir %s", g_ca); return -1; }
    static char line[256];
    static char b64[12288];
    static unsigned char der[9216];
    size_t bl = 0; int in = 0, found = 0;
    mbedtls_x509_crt *chain = NULL;
    while (fgets(line, sizeof line, f)) {
        if (!in) { if (!strncmp(line, "-----BEGIN CERTIFICATE-----", 27)) { in = 1; bl = 0; } continue; }
        if (!strncmp(line, "-----END CERTIFICATE-----", 25)) {
            in = 0;
            size_t dl = 0;
            if (mbedtls_base64_decode(der, sizeof der, &dl, (unsigned char *)b64, bl)) continue;
            if (!memmem(der, dl, child->issuer_raw.p, child->issuer_raw.len)) continue;
            if (!chain) {
                chain = mbedtls_calloc(1, sizeof *chain);
                if (!chain) break;
                mbedtls_x509_crt_init(chain);
            }
            mbedtls_x509_crt tmp; mbedtls_x509_crt_init(&tmp);
            int ok = !mbedtls_x509_crt_parse_der(&tmp, der, dl) &&
                     tmp.subject_raw.len == child->issuer_raw.len &&
                     !memcmp(tmp.subject_raw.p, child->issuer_raw.p, tmp.subject_raw.len);
            mbedtls_x509_crt_free(&tmp);
            if (ok && !mbedtls_x509_crt_parse_der(chain, der, dl)) found++;
            continue;
        }
        for (char *p = line; *p; p++)
            if (*p > ' ' && bl < sizeof b64) b64[bl++] = *p;
    }
    fclose(f);
    vlog("ca: %d raiz(es) candidata(s)", found);
    if (!found && chain) { mbedtls_x509_crt_free(chain); mbedtls_free(chain); chain = NULL; }
    *cands = chain;
    return 0;
}

static int vrfy_cb(void *ctx, mbedtls_x509_crt *crt, int depth, uint32_t *flags) {
    (void)ctx; (void)crt; (void)depth;
    /* reloj sin ajustar (p.ej. sin RTC/NTP): se toleran SOLO los errores de fecha */
    if (g_clock_bogus) *flags &= ~(MBEDTLS_X509_BADCERT_EXPIRED | MBEDTLS_X509_BADCERT_FUTURE);
    return 0;
}

static int tls_init(void) {
    if (g_tls_ready) return 0;
    time_t t = time(NULL); struct tm tm; gmtime_r(&t, &tm);
    g_clock_bogus = tm.tm_year + 1900 < 2025;
    if (g_clock_bogus) logf_("aviso: reloj sin ajustar (%d), se ignoran fechas de certificados", tm.tm_year + 1900);
    mbedtls_entropy_init(&g_ent);
    mbedtls_ctr_drbg_init(&g_drbg);
    mbedtls_ssl_config_init(&g_conf);
    if (mbedtls_ctr_drbg_seed(&g_drbg, mbedtls_entropy_func, &g_ent, (const unsigned char *)"hibynet", 7)) return -1;
    if (mbedtls_ssl_config_defaults(&g_conf, MBEDTLS_SSL_IS_CLIENT, MBEDTLS_SSL_TRANSPORT_STREAM, MBEDTLS_SSL_PRESET_DEFAULT)) return -1;
    mbedtls_ssl_conf_authmode(&g_conf, MBEDTLS_SSL_VERIFY_REQUIRED);
    mbedtls_ssl_conf_ca_cb(&g_conf, ca_cb, NULL);
    mbedtls_ssl_conf_verify(&g_conf, vrfy_cb, NULL);
    mbedtls_ssl_conf_rng(&g_conf, mbedtls_ctr_drbg_random, &g_drbg);
    mbedtls_ssl_conf_min_version(&g_conf, MBEDTLS_SSL_MAJOR_VERSION_3, MBEDTLS_SSL_MINOR_VERSION_3);
    g_tls_ready = 1;
    return 0;
}

/* ============================================================== conexion */
typedef struct {
    int fd, tls;
    mbedtls_ssl_context ssl;
    unsigned char buf[4096];
    int pos, len, eof;
} conn_t;

static int wait_fd(int fd, short ev) {
    for (;;) {
        double left = g_deadline - now_s();
        if (left <= 0) return 0;
        struct pollfd p = { fd, ev, 0 };
        int r = poll(&p, 1, (int)(left * 1000) + 1);
        if (r < 0 && errno == EINTR) continue;
        return r;
    }
}

static int bio_send(void *ctx, const unsigned char *b, size_t n) {
    conn_t *c = ctx;
    int w = wait_fd(c->fd, POLLOUT);
    if (w == 0) return MBEDTLS_ERR_SSL_TIMEOUT;
    if (w < 0) return MBEDTLS_ERR_NET_SEND_FAILED;
    ssize_t r = send(c->fd, b, n, MSG_NOSIGNAL);
    if (r < 0) return (errno == EAGAIN || errno == EINTR) ? MBEDTLS_ERR_SSL_WANT_WRITE : MBEDTLS_ERR_NET_SEND_FAILED;
    return (int)r;
}
static int bio_recv(void *ctx, unsigned char *b, size_t n) {
    conn_t *c = ctx;
    int w = wait_fd(c->fd, POLLIN);
    if (w == 0) return MBEDTLS_ERR_SSL_TIMEOUT;
    if (w < 0) return MBEDTLS_ERR_NET_RECV_FAILED;
    ssize_t r = recv(c->fd, b, n, 0);
    if (r < 0) {
        if (errno == EAGAIN || errno == EINTR) return MBEDTLS_ERR_SSL_WANT_READ;
        return errno == ECONNRESET ? MBEDTLS_ERR_NET_CONN_RESET : MBEDTLS_ERR_NET_RECV_FAILED;
    }
    return (int)r;
}

static int tcp_connect(const char *host, int port) {
    struct addrinfo hints, *res = NULL;
    memset(&hints, 0, sizeof hints);
    hints.ai_family = AF_UNSPEC; hints.ai_socktype = SOCK_STREAM;
    char ps[8]; snprintf(ps, sizeof ps, "%d", port);
    int e = getaddrinfo(host, ps, &hints, &res);
    if (e) { logf_("DNS %s: %s", host, gai_strerror(e)); return -1; }
    int fd = -1;
    for (int pass = 0; pass < 2 && fd < 0; pass++)          /* IPv4 primero */
        for (struct addrinfo *a = res; a && fd < 0; a = a->ai_next) {
            if ((pass == 0) != (a->ai_family == AF_INET)) continue;
            int s = socket(a->ai_family, SOCK_STREAM | SOCK_CLOEXEC, 0);
            if (s < 0) continue;
            fcntl(s, F_SETFL, O_NONBLOCK);
            int r = connect(s, a->ai_addr, a->ai_addrlen);
            if (r < 0 && errno == EINPROGRESS) {
                if (wait_fd(s, POLLOUT) > 0) {
                    int err = 0; socklen_t l = sizeof err;
                    getsockopt(s, SOL_SOCKET, SO_ERROR, &err, &l);
                    r = err ? -1 : 0;
                } else r = -1;
            }
            if (r == 0) { fcntl(s, F_SETFL, 0); fd = s; }
            else close(s);
        }
    freeaddrinfo(res);
    if (fd < 0) logf_("no se pudo conectar a %s:%d", host, port);
    else { int one = 1; setsockopt(fd, IPPROTO_TCP, TCP_NODELAY, &one, sizeof one); }
    return fd;
}

static void tls_err(const char *what, int r) {
    char b[160]; mbedtls_strerror(r, b, sizeof b);
    logf_("%s: -0x%04x %s", what, -r, b);
}

static int conn_open(conn_t *c, const char *host, int port, int tls) {
    memset(c, 0, sizeof *c);
    c->fd = tcp_connect(host, port);
    if (c->fd < 0) return -1;
    c->tls = tls;
    if (!tls) return 0;
    if (tls_init()) { logf_("tls init"); close(c->fd); return -1; }
    mbedtls_ssl_init(&c->ssl);
    if (mbedtls_ssl_setup(&c->ssl, &g_conf) || mbedtls_ssl_set_hostname(&c->ssl, host)) {
        logf_("tls setup"); goto fail;
    }
    mbedtls_ssl_set_bio(&c->ssl, c, bio_send, bio_recv, NULL);
    int r;
    while ((r = mbedtls_ssl_handshake(&c->ssl)) != 0) {
        if (r == MBEDTLS_ERR_SSL_WANT_READ || r == MBEDTLS_ERR_SSL_WANT_WRITE) continue;
        tls_err(host, r);
        uint32_t fl = mbedtls_ssl_get_verify_result(&c->ssl);
        if (fl && fl != (uint32_t)-1) {
            char vb[256]; mbedtls_x509_crt_verify_info(vb, sizeof vb, "  ", fl);
            fprintf(stderr, "%s", vb);
        }
        goto fail;
    }
    vlog("tls %s %s", mbedtls_ssl_get_version(&c->ssl), mbedtls_ssl_get_ciphersuite(&c->ssl));
    return 0;
fail:
    mbedtls_ssl_free(&c->ssl); close(c->fd); c->fd = -1;
    return -1;
}

static void conn_close(conn_t *c) {
    if (c->fd < 0) return;
    if (c->tls) { mbedtls_ssl_close_notify(&c->ssl); mbedtls_ssl_free(&c->ssl); }
    close(c->fd); c->fd = -1;
}

static int conn_write(conn_t *c, const char *b, int n) {
    while (n > 0) {
        int r;
        if (c->tls) {
            r = mbedtls_ssl_write(&c->ssl, (const unsigned char *)b, n);
            if (r == MBEDTLS_ERR_SSL_WANT_READ || r == MBEDTLS_ERR_SSL_WANT_WRITE) continue;
            if (r < 0) { tls_err("write", r); return -1; }
        } else {
            r = bio_send(c, (const unsigned char *)b, n);
            if (r == MBEDTLS_ERR_SSL_WANT_WRITE) continue;
            if (r < 0) { logf_("write: %s", r == MBEDTLS_ERR_SSL_TIMEOUT ? "timeout" : "error"); return -1; }
        }
        b += r; n -= r;
    }
    return 0;
}

/* lee del socket a b (sin pasar por el buffer). 0 = EOF, <0 error */
static int conn_raw_read(conn_t *c, unsigned char *b, int n) {
    for (;;) {
        int r;
        if (c->tls) {
            r = mbedtls_ssl_read(&c->ssl, b, n);
            if (r == MBEDTLS_ERR_SSL_WANT_READ || r == MBEDTLS_ERR_SSL_WANT_WRITE) continue;
            if (r == MBEDTLS_ERR_SSL_PEER_CLOSE_NOTIFY || r == 0) return 0;
            if (r == MBEDTLS_ERR_NET_CONN_RESET) return 0;   /* cierre sin close_notify */
            if (r < 0) { if (r == MBEDTLS_ERR_SSL_TIMEOUT) logf_("timeout"); else tls_err("read", r); return -1; }
        } else {
            r = bio_recv(c, b, n);
            if (r == MBEDTLS_ERR_SSL_WANT_READ) continue;
            if (r == MBEDTLS_ERR_NET_CONN_RESET) return 0;
            if (r < 0) { logf_(r == MBEDTLS_ERR_SSL_TIMEOUT ? "timeout" : "error de lectura"); return -1; }
        }
        if (g_idle && r > 0) deadline_reset();
        return r;
    }
}

static int conn_fill(conn_t *c) {
    if (c->pos < c->len) return 1;
    if (c->eof) return 0;
    int r = conn_raw_read(c, c->buf, sizeof c->buf);
    if (r <= 0) { c->eof = 1; return r; }
    c->pos = 0; c->len = r;
    return 1;
}
static int conn_read(conn_t *c, unsigned char *b, int n) {
    int r = conn_fill(c);
    if (r <= 0) return r;
    int k = c->len - c->pos; if (k > n) k = n;
    memcpy(b, c->buf + c->pos, k); c->pos += k;
    return k;
}
/* linea terminada en \n, sin \r\n. -1 error/EOF */
static int conn_line(conn_t *c, char *out, int cap) {
    int n = 0;
    for (;;) {
        if (conn_fill(c) <= 0) return n ? n : -1;
        char ch = c->buf[c->pos++];
        if (ch == '\n') break;
        if (n < cap - 1) out[n++] = ch;
    }
    if (n && out[n - 1] == '\r') n--;
    out[n] = 0;
    return n;
}

/* =================================================================== URL */
typedef struct { int tls, port; char host[256]; char path[2048]; } url_t;

static int url_parse(const char *u, url_t *o) {
    memset(o, 0, sizeof *o);
    if (!strncasecmp(u, "https://", 8)) { o->tls = 1; o->port = 443; u += 8; }
    else if (!strncasecmp(u, "http://", 7)) { o->tls = 0; o->port = 80; u += 7; }
    else return -1;
    size_t hl = strcspn(u, "/?#");
    const char *h = u, *e = u + hl;
    const char *at = memchr(h, '@', hl); if (at) h = at + 1;          /* sin credenciales */
    const char *colon = NULL;
    if (*h == '[') { const char *rb = memchr(h, ']', e - h); if (!rb) return -1;
        if ((size_t)(rb - h - 1) >= sizeof o->host) return -1;
        memcpy(o->host, h + 1, rb - h - 1); colon = (rb + 1 < e && rb[1] == ':') ? rb + 1 : NULL; }
    else { colon = memchr(h, ':', e - h);
        size_t n = (colon ? colon : e) - h; if (!n || n >= sizeof o->host) return -1;
        memcpy(o->host, h, n); }
    if (colon) o->port = atoi(colon + 1);
    if (o->port <= 0 || o->port > 65535) return -1;
    u = e;
    if (*u == '/' || *u == '?') {
        size_t pl = strcspn(u, "#");
        if (pl + 2 >= sizeof o->path) return -1;
        if (*u == '?') { o->path[0] = '/'; memcpy(o->path + 1, u, pl); }
        else memcpy(o->path, u, pl);
    } else strcpy(o->path, "/");
    /* espacios y bytes no ASCII en la ruta: se escapan */
    char tmp[sizeof o->path]; size_t k = 0;
    for (const unsigned char *p = (unsigned char *)o->path; *p && k + 4 < sizeof tmp; p++) {
        if (*p <= ' ' || *p >= 0x7f) k += sprintf(tmp + k, "%%%02X", *p);
        else tmp[k++] = *p;
    }
    tmp[k] = 0; strcpy(o->path, tmp);
    return 0;
}

/* resuelve Location relativa a la URL base */
static void url_join(const char *base, const char *loc, char *out, size_t cap) {
    if (!strncasecmp(loc, "http://", 7) || !strncasecmp(loc, "https://", 8)) { snprintf(out, cap, "%s", loc); return; }
    url_t b; url_parse(base, &b);
    const char *sch = b.tls ? "https" : "http";
    int defp = b.tls ? 443 : 80;
    char hp[300];
    if (b.port == defp) snprintf(hp, sizeof hp, "%s", b.host); else snprintf(hp, sizeof hp, "%s:%d", b.host, b.port);
    if (loc[0] == '/' && loc[1] == '/') snprintf(out, cap, "%s:%s", sch, loc);
    else if (loc[0] == '/') snprintf(out, cap, "%s://%s%s", sch, hp, loc);
    else {
        char dir[2048]; snprintf(dir, sizeof dir, "%s", b.path);
        char *q = strchr(dir, '?'); if (q) *q = 0;
        char *s = strrchr(dir, '/'); if (s) s[1] = 0;
        snprintf(out, cap, "%s://%s%s%s", sch, hp, dir, loc);
    }
}

static void urlenc(const char *s, char *out, size_t cap) {
    size_t k = 0;
    for (const unsigned char *p = (const unsigned char *)s; *p && k + 4 < cap; p++) {
        if ((*p >= 'a' && *p <= 'z') || (*p >= 'A' && *p <= 'Z') || (*p >= '0' && *p <= '9') ||
            *p == '-' || *p == '_' || *p == '.' || *p == '~') out[k++] = *p;
        else k += sprintf(out + k, "%%%02X", *p);
    }
    out[k] = 0;
}

/* ================================================================== HTTP */
typedef int (*sink_fn)(void *ctx, const unsigned char *d, int n);
typedef struct { long long total, got; char ctype[96]; int status; } http_info;
static long long g_range;   /* > 0: pedir "Range: bytes=N-" (reanudar una descarga) */
static long long g_range_to = -1;   /* >= g_range: "Range: bytes=N-M" (descarga por trozos) */
static int g_range_forced;  /* 1: usar Range aunque g_range sea 0 */
/* req (scrobbling): cuerpo de la peticion y cabeceras extra (Content-Type, Authorization) */
static const char *g_body; static size_t g_body_len; static const char *g_ctype, *g_auth;

/* method "GET"/"HEAD". follow: seguir redirecciones. Devuelve status HTTP o -1. */
static int http_req(const char *method, const char *url0, int follow, sink_fn sink, void *ctx,
                    http_info *info, char *loc_out, size_t loc_cap) {
    char url[4096]; snprintf(url, sizeof url, "%s", url0);
    http_info dummy; if (!info) info = &dummy;
    memset(info, 0, sizeof *info); info->total = -1;
    for (int hop = 0; hop < 8; hop++) {
        url_t u;
        if (url_parse(url, &u)) { logf_("URL invalida: %s", url); return -1; }
        deadline_reset();
        vlog("%s %s", method, url);
        conn_t *c = calloc(1, sizeof *c);
        if (!c) return -1;
        if (conn_open(c, u.host, u.port, u.tls)) { free(c); return -1; }
        char req[3072], rng[48] = "", extra[700] = "";
        if (g_range_forced || g_range > 0) {
            if (g_range_to >= g_range) snprintf(rng, sizeof rng, "Range: bytes=%lld-%lld\r\n", g_range, g_range_to);
            else snprintf(rng, sizeof rng, "Range: bytes=%lld-\r\n", g_range);
        }
        if (g_body) snprintf(extra, sizeof extra, "Content-Type: %s\r\nContent-Length: %zu\r\n", g_ctype ? g_ctype : "application/x-www-form-urlencoded", g_body_len);
        if (g_auth) { size_t k = strlen(extra); snprintf(extra + k, sizeof extra - k, "Authorization: %s\r\n", g_auth); }
        int defp = u.tls ? 443 : 80;
        char hostHdr[300];
        if (u.port == defp) snprintf(hostHdr, sizeof hostHdr, "%s", u.host); else snprintf(hostHdr, sizeof hostHdr, "%s:%d", u.host, u.port);
        int rl = snprintf(req, sizeof req,
            "%s %s HTTP/1.1\r\nHost: %s\r\nUser-Agent: %s\r\nAccept: */*\r\n"
            "Accept-Encoding: identity\r\n%s%sConnection: close\r\n\r\n", method, u.path, hostHdr, g_ua, rng, extra);
        if (rl >= (int)sizeof req || conn_write(c, req, rl)) { conn_close(c); free(c); return -1; }
        if (g_body && g_body_len && conn_write(c, g_body, (int)g_body_len)) { conn_close(c); free(c); return -1; }
        char line[2048];
        if (conn_line(c, line, sizeof line) < 0) { logf_("sin respuesta de %s", u.host); conn_close(c); free(c); return -1; }
        int status = 0;
        if (sscanf(line, "HTTP/%*d.%*d %d", &status) != 1) { logf_("respuesta no HTTP"); conn_close(c); free(c); return -1; }
        long long clen = -1; int chunked = 0; char loc[2048] = "";
        info->ctype[0] = 0;
        for (;;) {
            int n = conn_line(c, line, sizeof line);
            if (n < 0) { logf_("cabeceras cortadas"); conn_close(c); free(c); return -1; }
            if (n == 0) break;
            char *v = strchr(line, ':'); if (!v) continue;
            *v++ = 0; while (*v == ' ' || *v == '\t') v++;
            if (!strcasecmp(line, "content-length")) clen = atoll(v);
            else if (!strcasecmp(line, "transfer-encoding") && strcasestr(v, "chunked")) chunked = 1;
            else if (!strcasecmp(line, "location")) snprintf(loc, sizeof loc, "%s", v);
            else if (!strcasecmp(line, "content-type")) snprintf(info->ctype, sizeof info->ctype, "%s", v);
        }
        vlog("-> %d len=%lld%s", status, clen, chunked ? " chunked" : "");
        if (status >= 300 && status < 400 && loc[0]) {
            char nu[4096]; url_join(url, loc, nu, sizeof nu);
            conn_close(c); free(c);
            if (loc_out) snprintf(loc_out, loc_cap, "%s", nu);
            if (!follow) return status;
            snprintf(url, sizeof url, "%s", nu);
            continue;
        }
        if (!strcmp(method, "HEAD") || status == 204 || status == 304) { conn_close(c); free(c); return status; }
        info->total = chunked ? -1 : clen;
        info->status = status;
        unsigned char buf[4096];
        int rc = 0;
        if (chunked) {
            for (;;) {
                if (conn_line(c, line, sizeof line) < 0) { rc = -1; break; }
                if (!line[0]) continue;
                long long cs = strtoll(line, NULL, 16);
                if (cs <= 0) break;
                while (cs > 0) {
                    int n = conn_read(c, buf, cs < (long long)sizeof buf ? (int)cs : (int)sizeof buf);
                    if (n <= 0) { rc = -1; break; }
                    cs -= n; info->got += n;
                    if (sink && sink(ctx, buf, n)) { rc = -2; break; }
                }
                if (rc) break;
            }
        } else {
            long long left = clen;
            while (left != 0) {
                int want = sizeof buf;
                if (left > 0 && left < want) want = (int)left;
                int n = conn_read(c, buf, want);
                if (n < 0) { rc = -1; break; }
                if (n == 0) { if (left > 0) rc = -1; break; }
                if (left > 0) left -= n;
                info->got += n;
                if (sink && sink(ctx, buf, n)) { rc = -2; break; }
            }
        }
        conn_close(c); free(c);
        if (rc == -1) { logf_("respuesta incompleta (%lld bytes)", info->got); return -1; }
        if (rc == -2) return -1;
        return status;
    }
    logf_("demasiadas redirecciones");
    return -1;
}

/* --- sinks */
typedef struct { char *p; size_t n, cap, max; } mbuf;
static int sink_mem(void *ctx, const unsigned char *d, int n) {
    mbuf *m = ctx;
    if (m->n + n + 1 > m->max) { logf_("respuesta demasiado grande (>%zu)", m->max); return -1; }
    if (m->n + n + 1 > m->cap) {
        size_t nc = m->cap ? m->cap : 16384;
        while (nc < m->n + n + 1) nc *= 2;
        if (nc > m->max) nc = m->max;
        char *np = realloc(m->p, nc); if (!np) return -1;
        m->p = np; m->cap = nc;
    }
    memcpy(m->p + m->n, d, n); m->n += n; m->p[m->n] = 0;
    return 0;
}

/* --- environment shared by every program built on this core:
 * HIBYNET_VERBOSE=1, HIBYNET_TIMEOUT=s (1..600), HIBYNET_UA=text, HIBYNET_CA=path of cacert.pem
 * (default: beside the program, then the copy that ships with the firmware) */
#ifndef NET_CA_FALLBACK
#define NET_CA_FALLBACK "/usr/data/hibymod/shell/cacert.pem"
#endif
static void net_env_init(void) {
    g_verbose = getenv("HIBYNET_VERBOSE") != NULL;
    if (getenv("HIBYNET_TIMEOUT")) { double t = atof(getenv("HIBYNET_TIMEOUT")); if (t >= 1 && t <= 600) g_timeout = t; }
    { const char *ua = getenv("HIBYNET_UA"); int ok = ua && ua[0] && strlen(ua) < 120;
      for (const char *q = ua; ok && *q; q++) if ((unsigned char)*q < 0x20 || (unsigned char)*q > 0x7e) ok = 0;
      if (ok) g_ua = ua; }
    const char *ca = getenv("HIBYNET_CA");
    if (ca) snprintf(g_ca, sizeof g_ca, "%s", ca);
    else {
        char exe[900]; ssize_t n = readlink("/proc/self/exe", exe, sizeof exe - 1);
        if (n > 0) { exe[n] = 0; char *s = strrchr(exe, '/'); if (s) *s = 0; snprintf(g_ca, sizeof g_ca, "%s/cacert.pem", exe); }
        else snprintf(g_ca, sizeof g_ca, "cacert.pem");
        if (access(g_ca, R_OK) && !access(NET_CA_FALLBACK, R_OK)) snprintf(g_ca, sizeof g_ca, "%s", NET_CA_FALLBACK);
    }
}
