#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include <stdarg.h>
#include <errno.h>
#include <unistd.h>
#include <time.h>
#include <sys/socket.h>
#include <netdb.h>
#include "http.h"
#include "tls.h"

#define HTTP_READER_BUF 1024u
#define HTTP_BODY_BUF 2048u

typedef struct http_reader
{
    int fd;
    tls_conn_t *tls;
    int timeout_ms;
    uint8_t buf[HTTP_READER_BUF];
    size_t pos;
    size_t len;
} http_reader_t;

static void http_logf(http_log_fn fn, void *ctx, const char *fmt, ...)
{
    char buf[512];
    va_list ap;

    if (fn == NULL)
        return;
    va_start(ap, fmt);
    vsnprintf(buf, sizeof(buf), fmt, ap);
    va_end(ap);
    fn(ctx, buf);
}

static unsigned long long now_ms(void)
{
    struct timespec ts;

    if (clock_gettime(CLOCK_MONOTONIC, &ts) != 0)
        return 0;
    return (unsigned long long)ts.tv_sec * 1000ull +
           (unsigned long long)ts.tv_nsec / 1000000ull;
}

static int ci_ncmp(const char *a, const char *b, size_t n)
{
    size_t i;

    for (i = 0; i < n; i++)
    {
        char ca = a[i];
        char cb = b[i];

        if (ca >= 'A' && ca <= 'Z')
            ca = (char)(ca - ('A' - 'a'));
        if (cb >= 'A' && cb <= 'Z')
            cb = (char)(cb - ('A' - 'a'));
        if (ca != cb)
            return 1;
        if (ca == '\0')
            return 0;
    }
    return 0;
}

static int ci_contains(const char *haystack, const char *needle)
{
    size_t nlen = strlen(needle);

    while (*haystack != '\0')
    {
        if (ci_ncmp(haystack, needle, nlen) == 0)
            return 1;
        haystack++;
    }
    return 0;
}

static int hr_fill(http_reader_t *r)
{
    unsigned long long deadline =
        now_ms() + (unsigned long long)r->timeout_ms;

    for (;;)
    {
        ssize_t n;

        if (r->tls != NULL)
        {
            n = tls_read(r->tls, r->buf, sizeof(r->buf));
            if (n < 0 && errno == EINTR)
                continue;
        }
        else
        {
            n = recv(r->fd, r->buf, sizeof(r->buf), 0);
        }

        if (n > 0)
        {
            r->pos = 0;
            r->len = (size_t)n;
            return 1;
        }
        if (n == 0)
            return 0;
        if (errno == EINTR)
            continue;
        if (errno == EAGAIN || errno == EWOULDBLOCK)
        {
            if (now_ms() >= deadline)
            {
                errno = ETIMEDOUT;
                return -1;
            }
            sleep(10);
            continue;
        }
        return -1;
    }
}

/* 返回 1=读到字节，0=EOF，-1=错误/超时 */
static int hr_getc(http_reader_t *r, uint8_t *c)
{
    if (r->pos >= r->len)
    {
        int rc = hr_fill(r);

        if (rc <= 0)
            return rc;
    }
    *c = r->buf[r->pos++];
    return 1;
}

static int hr_read(http_reader_t *r, void *dst, size_t cap, size_t *got)
{
    uint8_t *p = (uint8_t *)dst;
    size_t done = 0;

    while (done < cap)
    {
        size_t avail;
        size_t take;

        if (r->pos >= r->len)
        {
            int rc = hr_fill(r);

            if (rc < 0)
                return -1;
            if (rc == 0)
                break;
        }
        avail = r->len - r->pos;
        take = cap - done;
        if (take > avail)
            take = avail;
        memcpy(p + done, r->buf + r->pos, take);
        r->pos += take;
        done += take;
    }
    *got = done;
    return 0;
}

static int hr_getline(http_reader_t *r, char *out, size_t cap)
{
    size_t n = 0;

    for (;;)
    {
        uint8_t b;
        int rc = hr_getc(r, &b);

        if (rc < 0)
            return -1;
        if (rc == 0)
        {
            if (n == 0)
                return 0;
            break;
        }
        if (b == '\n')
            break;
        if (b == '\r')
            continue;
        if (n + 1 < cap)
            out[n++] = (char)b;
    }
    out[n] = '\0';
    return 1;
}

static int send_all(int fd, const void *buf, size_t len)
{
    const uint8_t *p = (const uint8_t *)buf;
    size_t off = 0;

    while (off < len)
    {
        ssize_t n = send(fd, p + off, len - off, 0);

        if (n < 0)
        {
            if (errno == EINTR)
                continue;
            return -1;
        }
        if (n == 0)
            return -1;
        off += (size_t)n;
    }
    return 0;
}

static int parse_url_ex(const char *url, http_url_t *out, const char **err)
{
    const char *p = url;
    const char *hs;
    size_t hlen;
    unsigned long port_v;
    size_t plen;

    if (err != NULL)
        *err = "bad URL";
    if (url == NULL || out == NULL)
        return -1;
    memset(out, 0, sizeof(*out));
    if (strncmp(p, "http://", 7) == 0)
    {
        out->use_tls = 0;
        port_v = 80;
        p += 7;
    }
    else if (strncmp(p, "https://", 8) == 0)
    {
        out->use_tls = 1;
        port_v = 443;
        p += 8;
    }
    else
    {
        if (err != NULL)
            *err = "only http:// and https:// URLs are supported";
        return -1;
    }
    hs = p;
    while (*p != '\0' && *p != '/' && *p != ':' && *p != '?')
        p++;
    hlen = (size_t)(p - hs);
    if (hlen == 0 || hlen >= sizeof(out->host))
    {
        if (err != NULL)
            *err = "bad host";
        return -1;
    }
    memcpy(out->host, hs, hlen);
    out->host[hlen] = '\0';

    if (*p == ':')
    {
        int digits = 0;

        p++;
        port_v = 0;
        while (*p >= '0' && *p <= '9')
        {
            port_v = port_v * 10u + (unsigned long)(*p - '0');
            if (port_v > 65535u)
            {
                if (err != NULL)
                    *err = "bad port";
                return -1;
            }
            digits++;
            p++;
        }
        if (digits == 0 || port_v == 0)
        {
            if (err != NULL)
                *err = "bad port";
            return -1;
        }
    }
    out->port = (uint16_t)port_v;

    if (*p == '\0')
    {
        strcpy(out->path, "/");
    }
    else if (*p == '?')
    {
        plen = strlen(p);
        if (plen + 2 > sizeof(out->path))
        {
            if (err != NULL)
                *err = "URL too long";
            return -1;
        }
        out->path[0] = '/';
        memcpy(out->path + 1, p, plen + 1);
    }
    else if (*p == '/')
    {
        plen = strlen(p);
        if (plen + 1 > sizeof(out->path))
        {
            if (err != NULL)
                *err = "URL too long";
            return -1;
        }
        memcpy(out->path, p, plen + 1);
    }
    else
    {
        if (err != NULL)
            *err = "bad URL";
        return -1;
    }
    return 0;
}

int http_parse_url(const char *url, http_url_t *out)
{
    const char *err = NULL;

    if (parse_url_ex(url, out, &err) != 0)
    {
        errno = EINVAL;
        return -1;
    }
    return 0;
}

static int parse_status(const char *line)
{
    int code;

    if (strncmp(line, "HTTP/", 5) != 0)
        return -1;
    while (*line != '\0' && *line != ' ')
        line++;
    while (*line == ' ')
        line++;
    if (!(line[0] >= '0' && line[0] <= '9' &&
          line[1] >= '0' && line[1] <= '9' &&
          line[2] >= '0' && line[2] <= '9'))
        return -1;
    code = (line[0] - '0') * 100 + (line[1] - '0') * 10 +
           (line[2] - '0');
    return code;
}

static int parse_size(const char *s, unsigned long *out)
{
    unsigned long v = 0;
    int digits = 0;

    while (*s == ' ' || *s == '\t')
        s++;
    while (*s >= '0' && *s <= '9')
    {
        v = v * 10u + (unsigned long)(*s - '0');
        digits++;
        s++;
    }
    if (digits == 0)
        return -1;
    *out = v;
    return 0;
}

static int is_redirect_status(int status)
{
    return status == 301 || status == 302 || status == 303 ||
           status == 307 || status == 308;
}

static int emit_body(http_body_fn cb, void *ctx, const uint8_t *data,
                     size_t len)
{
    if (len == 0 || cb == NULL)
        return 0;
    if (cb(ctx, data, len) != 0)
    {
        errno = EIO;
        return -1;
    }
    return 0;
}

static int read_chunked_body(http_reader_t *r, http_body_fn cb, void *ctx)
{
    char line[256];
    uint8_t out[HTTP_BODY_BUF];

    for (;;)
    {
        unsigned long size = 0;
        const char *p;
        int digits = 0;
        size_t rem;
        int rc = hr_getline(r, line, sizeof(line));

        if (rc <= 0)
            return -1;
        p = line;
        while (*p == ' ' || *p == '\t')
            p++;
        for (;;)
        {
            unsigned long d;

            if (*p >= '0' && *p <= '9')
                d = (unsigned long)(*p - '0');
            else if (*p >= 'a' && *p <= 'f')
                d = (unsigned long)(*p - 'a' + 10);
            else if (*p >= 'A' && *p <= 'F')
                d = (unsigned long)(*p - 'A' + 10);
            else
                break;
            if (size > (0x7FFFFFFFul - d) / 16ul)
                return -1;
            size = size * 16ul + d;
            digits++;
            p++;
        }
        if (digits == 0)
            return -1;
        if (size == 0)
        {
            for (;;)
            {
                rc = hr_getline(r, line, sizeof(line));
                if (rc <= 0 || line[0] == '\0')
                    break;
            }
            return 0;
        }
        rem = (size_t)size;
        while (rem > 0)
        {
            size_t want = rem > sizeof(out) ? sizeof(out) : rem;
            size_t got = 0;

            if (hr_read(r, out, want, &got) != 0 || got == 0)
                return -1;
            if (emit_body(cb, ctx, out, got) != 0)
                return -1;
            rem -= got;
        }
        {
            uint8_t crlf[2];
            size_t got = 0;

            if (hr_read(r, crlf, 2, &got) != 0 || got < 2)
                return -1;
        }
    }
}

static int read_body(http_reader_t *r, int chunked, long content_length,
                     http_body_fn cb, void *ctx)
{
    uint8_t body[HTTP_BODY_BUF];

    if (chunked)
        return read_chunked_body(r, cb, ctx);
    if (content_length >= 0)
    {
        unsigned long rem = (unsigned long)content_length;

        while (rem > 0)
        {
            size_t want = rem > sizeof(body) ? sizeof(body) : (size_t)rem;
            size_t got = 0;

            if (hr_read(r, body, want, &got) != 0)
                return -1;
            if (got == 0)
                break;
            if (emit_body(cb, ctx, body, got) != 0)
                return -1;
            rem -= got;
        }
        return 0;
    }
    for (;;)
    {
        size_t got = 0;

        if (hr_read(r, body, sizeof(body), &got) != 0)
            return -1;
        if (got == 0)
            break;
        if (emit_body(cb, ctx, body, got) != 0)
            return -1;
    }
    return 0;
}

static int apply_redirect(http_url_t *url, const char *loc)
{
    char new_url[1024];
    const char *err = NULL;
    http_url_t next;

    if (loc == NULL || loc[0] == '\0')
        return -1;
    if (strncmp(loc, "http://", 7) == 0 || strncmp(loc, "https://", 8) == 0)
    {
        if (parse_url_ex(loc, &next, &err) != 0)
            return -1;
        *url = next;
        return 0;
    }
    if (loc[0] == '/' && loc[1] == '/')
    {
        if (snprintf(new_url, sizeof(new_url), "%s:%s",
                     url->use_tls ? "https" : "http", loc) >=
            (int)sizeof(new_url))
            return -1;
        if (parse_url_ex(new_url, &next, &err) != 0)
            return -1;
        *url = next;
        return 0;
    }
    if (loc[0] == '/')
    {
        if (strlen(loc) + 1 > sizeof(url->path))
            return -1;
        strcpy(url->path, loc);
        return 0;
    }
    {
        const char *slash = NULL;
        const char *q;
        size_t base_len;
        size_t loc_len = strlen(loc);

        for (q = url->path; *q != '\0'; q++)
        {
            if (*q == '/')
                slash = q;
        }
        base_len = slash != NULL ? (size_t)(slash - url->path + 1) : 1u;
        if (base_len + loc_len + 1 > sizeof(url->path))
            return -1;
        if (slash == NULL)
        {
            url->path[0] = '/';
            memcpy(url->path + 1, loc, loc_len + 1);
        }
        else
        {
            memcpy(url->path + base_len, loc, loc_len + 1);
        }
        return 0;
    }
}

static void close_conn(int fd, tls_conn_t *tls)
{
    if (tls != NULL)
        tls_close(tls);
    if (fd >= 0)
        close(fd);
}

/* 返回 0=已获取响应并读完 body，1=需要跟随重定向，-1=可重试失败，-2=致命失败 */
static int http_fetch_once(const http_url_t *url, const http_request_t *req,
                           http_response_t *resp)
{
    char host_hdr[300];
    char reqbuf[1536];
    struct addrinfo hints;
    struct addrinfo *ai = NULL;
    struct addrinfo *p;
    int fd = -1;
    tls_conn_t *tls = NULL;
    int rc;
    int status = 0;
    int chunked = 0;
    long content_length = -1;
    char line[1024];
    char loc[HTTP_LOCATION_MAX];
    http_reader_t reader;
    int req_len;
    int connect_errno = 0;
    int timeout_ms = req->timeout_ms > 0 ? req->timeout_ms
                                         : HTTP_DEFAULT_TIMEOUT_MS;
    const char *ua = (req->user_agent != NULL && req->user_agent[0] != '\0')
                         ? req->user_agent
                         : "csos-http/1.0";
    http_response_t out;

    memset(loc, 0, sizeof(loc));
    memset(&out, 0, sizeof(out));
    out.status = 0;
    out.content_length = -1;
    out.chunked = 0;
    out.final_url = *url;

    if ((!url->use_tls && url->port == 80) ||
        (url->use_tls && url->port == 443))
        snprintf(host_hdr, sizeof(host_hdr), "%s", url->host);
    else
        snprintf(host_hdr, sizeof(host_hdr), "%s:%u", url->host,
                 (unsigned)url->port);

    memset(&hints, 0, sizeof(hints));
    hints.ai_family = AF_INET;
    hints.ai_socktype = SOCK_STREAM;
    rc = getaddrinfo(url->host, NULL, &hints, &ai);
    if (rc != 0)
    {
        http_logf(req->on_log, req->ctx, "%s: %s", url->host,
                  gai_strerror(rc));
        return (rc == EAI_NONAME || rc == EAI_FAMILY || rc == EAI_SERVICE)
                   ? -2
                   : -1;
    }

    for (p = ai; p != NULL; p = p->ai_next)
    {
        struct sockaddr_in *sa = (struct sockaddr_in *)p->ai_addr;
        uint32_t ip;

        sa->sin_port = htons(url->port);
        ip = ntohl(sa->sin_addr.s_addr);
        http_logf(req->on_log, req->ctx,
                  "connecting %s (%u.%u.%u.%u:%u)", url->host,
                  (unsigned)((ip >> 24) & 0xFFu),
                  (unsigned)((ip >> 16) & 0xFFu),
                  (unsigned)((ip >> 8) & 0xFFu),
                  (unsigned)(ip & 0xFFu), (unsigned)url->port);
        fd = socket(p->ai_family, p->ai_socktype | SOCK_NONBLOCK,
                    p->ai_protocol);
        if (fd < 0)
            continue;
        if (connect(fd, p->ai_addr, p->ai_addrlen) == 0)
            break;
        connect_errno = errno;
        http_logf(req->on_log, req->ctx, "connect failed errno=%d", errno);
        close(fd);
        fd = -1;
    }
    freeaddrinfo(ai);
    if (fd < 0)
    {
        if (connect_errno == ENETUNREACH || connect_errno == ENODEV)
            return -2;
        return -1;
    }

    if (url->use_tls)
    {
        int e;

        http_logf(req->on_log, req->ctx, "TLS handshake with %s:%u",
                  url->host, (unsigned)url->port);
        tls = tls_connect(fd, url->host, timeout_ms);
        if (tls == NULL)
        {
            e = errno;
            http_logf(req->on_log, req->ctx,
                      "TLS handshake failed errno=%d", e);
            close(fd);
            errno = e;
            return -2;
        }
    }

    req_len = snprintf(reqbuf, sizeof(reqbuf),
                       "GET %s HTTP/1.1\r\n"
                       "Host: %s\r\n"
                       "User-Agent: %s\r\n"
                       "Accept: */*\r\n"
                       "Connection: close\r\n"
                       "\r\n",
                       url->path, host_hdr, ua);
    if (req_len <= 0 || (size_t)req_len >= sizeof(reqbuf))
    {
        http_logf(req->on_log, req->ctx, "request too long");
        close_conn(fd, tls);
        return -2;
    }
    if ((tls != NULL &&
         tls_write(tls, reqbuf, (size_t)req_len) != (ssize_t)req_len) ||
        (tls == NULL && send_all(fd, reqbuf, (size_t)req_len) != 0))
    {
        int e = errno;

        close_conn(fd, tls);
        errno = e;
        return -1;
    }

    memset(&reader, 0, sizeof(reader));
    reader.fd = fd;
    reader.tls = tls;
    reader.timeout_ms = timeout_ms;
    rc = hr_getline(&reader, line, sizeof(line));
    if (rc <= 0)
    {
        int e = errno != 0 ? errno : ETIMEDOUT;

        http_logf(req->on_log, req->ctx, "empty response");
        close_conn(fd, tls);
        errno = e;
        return -1;
    }
    status = parse_status(line);
    if (status < 0)
    {
        http_logf(req->on_log, req->ctx, "bad HTTP response");
        close_conn(fd, tls);
        return -1;
    }
    http_logf(req->on_log, req->ctx, "%s", line);

    for (;;)
    {
        rc = hr_getline(&reader, line, sizeof(line));
        if (rc < 0)
        {
            http_logf(req->on_log, req->ctx, "bad response headers");
            close_conn(fd, tls);
            return -1;
        }
        if (rc == 0 || line[0] == '\0')
            break;
        if (ci_ncmp(line, "Content-Length:", 15) == 0)
        {
            unsigned long v;

            if (parse_size(line + 15, &v) == 0)
                content_length = (long)v;
        }
        else if (ci_ncmp(line, "Transfer-Encoding:", 18) == 0)
        {
            if (ci_contains(line + 18, "chunked"))
                chunked = 1;
        }
        else if (ci_ncmp(line, "Location:", 9) == 0)
        {
            const char *v = line + 9;
            size_t n;

            while (*v == ' ' || *v == '\t')
                v++;
            n = strlen(v);
            if (n >= sizeof(loc))
                n = sizeof(loc) - 1;
            memcpy(loc, v, n);
            loc[n] = '\0';
        }
    }

    out.status = status;
    out.content_length = content_length;
    out.chunked = chunked;
    memcpy(out.location, loc, sizeof(out.location));

    if (is_redirect_status(status) && loc[0] != '\0')
    {
        close_conn(fd, tls);
        *resp = out;
        return 1;
    }

    if (req->on_headers != NULL && req->on_headers(req->ctx, &out) != 0)
    {
        close_conn(fd, tls);
        return -2;
    }

    if (read_body(&reader, chunked, content_length, req->on_body,
                  req->ctx) != 0)
    {
        http_logf(req->on_log, req->ctx, "body read failed errno=%d",
                  errno);
        close_conn(fd, tls);
        return -1;
    }
    close_conn(fd, tls);
    *resp = out;
    return 0;
}

int http_get(const http_request_t *req, http_response_t *resp)
{
    http_url_t url;
    const char *err = NULL;
    int attempts;
    int max_redirects;
    int retry_delay_ms;
    int redirects = 0;

    if (req == NULL || req->url == NULL || resp == NULL)
    {
        errno = EINVAL;
        return -2;
    }
    if (parse_url_ex(req->url, &url, &err) != 0)
    {
        http_logf(req->on_log, req->ctx, "%s", err != NULL ? err : "bad URL");
        errno = EINVAL;
        return -2;
    }
    attempts = req->attempts > 0 ? req->attempts : 1;
    max_redirects = req->max_redirects < 0 ? HTTP_DEFAULT_MAX_REDIRECTS
                                           : req->max_redirects;
    retry_delay_ms = req->retry_delay_ms < 0 ? HTTP_DEFAULT_RETRY_DELAY_MS
                                             : req->retry_delay_ms;
    memset(resp, 0, sizeof(*resp));
    resp->content_length = -1;
    resp->final_url = url;

    for (;;)
    {
        int attempt;
        int result = -1;

        for (attempt = 1; attempt <= attempts; attempt++)
        {
            result = http_fetch_once(&url, req, resp);
            if (result == 0 || result == 1 || result == -2)
                break;
            http_logf(req->on_log, req->ctx, "try %d/%d failed", attempt,
                      attempts);
            if (attempt < attempts && retry_delay_ms > 0)
                sleep((unsigned long)retry_delay_ms);
        }
        if (result == -2)
            return -2;
        if (result < 0)
        {
            http_logf(req->on_log, req->ctx, "giving up after %d tries",
                      attempts);
            return -1;
        }
        if (result == 0)
            return 0;
        if (redirects >= max_redirects)
        {
            http_logf(req->on_log, req->ctx, "too many redirects");
            return -2;
        }
        redirects++;
        if (apply_redirect(&url, resp->location) != 0)
        {
            http_logf(req->on_log, req->ctx, "bad redirect '%s'",
                      resp->location);
            return -2;
        }
        http_logf(req->on_log, req->ctx, "redirect %d -> %s://%s:%u%s",
                  redirects, url.use_tls ? "https" : "http", url.host,
                  (unsigned)url.port, url.path);
    }
}
