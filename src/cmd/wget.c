#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include <errno.h>
#include <unistd.h>
#include <fcntl.h>
#include <time.h>
#include <sys/socket.h>
#include <netdb.h>
#include "netutil.h"
#include "tls.h"

#define WGET_READER_BUF 1024u
#define WGET_BODY_BUF 2048u
#define WGET_MAX_REDIRECTS 5
#define WGET_DEFAULT_TIMEOUT_MS 10000
#define WGET_DEFAULT_TRIES 3

typedef struct http_reader
{
    int fd;
    tls_conn_t *tls;
    int timeout_ms;
    uint8_t buf[WGET_READER_BUF];
    size_t pos;
    size_t len;
} http_reader_t;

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

static int write_all(int fd, const void *buf, size_t len)
{
    const uint8_t *p = (const uint8_t *)buf;
    size_t off = 0;

    while (off < len)
    {
        ssize_t n = write(fd, p + off, len - off);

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

static int parse_url(const char *url, char *host, size_t host_cap,
                     uint16_t *port, char *path, size_t path_cap,
                     int *use_tls)
{
    const char *p = url;
    const char *hs;
    size_t hlen;
    unsigned long port_v;
    size_t plen;

    if (strncmp(p, "http://", 7) == 0)
    {
        *use_tls = 0;
        port_v = 80;
        p += 7;
    }
    else if (strncmp(p, "https://", 8) == 0)
    {
        *use_tls = 1;
        port_v = 443;
        p += 8;
    }
    else
    {
        fprintf(stderr, "wget: only http:// and https:// URLs are supported\n");
        return -1;
    }
    hs = p;
    while (*p != '\0' && *p != '/' && *p != ':' && *p != '?')
        p++;
    hlen = (size_t)(p - hs);
    if (hlen == 0 || hlen >= host_cap)
    {
        fprintf(stderr, "wget: bad host\n");
        return -1;
    }
    memcpy(host, hs, hlen);
    host[hlen] = '\0';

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
                fprintf(stderr, "wget: bad port\n");
                return -1;
            }
            digits++;
            p++;
        }
        if (digits == 0 || port_v == 0)
        {
            fprintf(stderr, "wget: bad port\n");
            return -1;
        }
    }
    *port = (uint16_t)port_v;

    if (*p == '\0')
    {
        if (path_cap < 2)
            return -1;
        strcpy(path, "/");
    }
    else if (*p == '?')
    {
        plen = strlen(p);
        if (plen + 2 > path_cap)
        {
            fprintf(stderr, "wget: URL too long\n");
            return -1;
        }
        path[0] = '/';
        memcpy(path + 1, p, plen + 1);
    }
    else if (*p == '/')
    {
        plen = strlen(p);
        if (plen + 1 > path_cap)
        {
            fprintf(stderr, "wget: URL too long\n");
            return -1;
        }
        memcpy(path, p, plen + 1);
    }
    else
    {
        fprintf(stderr, "wget: bad URL\n");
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

static int read_chunked_body(http_reader_t *r, int out_fd)
{
    char line[256];
    uint8_t out[WGET_BODY_BUF];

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
            if (write_all(out_fd, out, got) != 0)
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
                     int out_fd)
{
    uint8_t body[WGET_BODY_BUF];

    if (chunked)
        return read_chunked_body(r, out_fd);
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
            if (write_all(out_fd, body, got) != 0)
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
        if (write_all(out_fd, body, got) != 0)
            return -1;
    }
    return 0;
}

static int apply_redirect(char *host, size_t host_cap, uint16_t *port,
                          char *path, size_t path_cap, int *use_tls,
                          const char *loc)
{
    char new_url[1024];
    char nh[256];
    char np[512];
    uint16_t nport = 80;
    int ntls = 0;

    if (strncmp(loc, "http://", 7) == 0 || strncmp(loc, "https://", 8) == 0)
    {
        if (parse_url(loc, nh, sizeof(nh), &nport, np, sizeof(np), &ntls) != 0)
            return -1;
        if (strlen(nh) >= host_cap || strlen(np) >= path_cap)
            return -1;
        strcpy(host, nh);
        strcpy(path, np);
        *port = nport;
        *use_tls = ntls;
        return 0;
    }
    if (loc[0] == '/' && loc[1] == '/')
    {
        if (snprintf(new_url, sizeof(new_url), "%s:%s",
                     *use_tls ? "https" : "http", loc) >=
            (int)sizeof(new_url))
            return -1;
        return apply_redirect(host, host_cap, port, path, path_cap,
                              use_tls, new_url);
    }
    if (loc[0] == '/')
    {
        if (strlen(loc) + 1 > path_cap)
            return -1;
        strcpy(path, loc);
        return 0;
    }
    {
        const char *slash = NULL;
        const char *q;
        size_t base_len;
        size_t loc_len = strlen(loc);

        for (q = path; *q != '\0'; q++)
        {
            if (*q == '/')
                slash = q;
        }
        base_len = slash != NULL ? (size_t)(slash - path + 1) : 1u;
        if (base_len + loc_len + 1 > path_cap)
            return -1;
        if (slash == NULL)
        {
            path[0] = '/';
            memcpy(path + 1, loc, loc_len + 1);
        }
        else
        {
            memcpy(path + base_len, loc, loc_len + 1);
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

/* 返回 0=已获取响应并写 body，1=需要跟随重定向，-1=可重试失败，-2=致命失败 */
static int http_fetch_once(const char *host, uint16_t port, int use_tls,
                           const char *path, int timeout_ms,
                           const char *out_path, char *loc, size_t loc_cap,
                           int *status_out)
{
    char host_hdr[300];
    char req[1536];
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
    http_reader_t reader;
    int req_len;
    int out_fd = STDOUT_FILENO;
    int out_is_file = 0;
    int connect_errno = 0;

    if (loc != NULL && loc_cap > 0)
        loc[0] = '\0';
    if ((!use_tls && port == 80) || (use_tls && port == 443))
        snprintf(host_hdr, sizeof(host_hdr), "%s", host);
    else
        snprintf(host_hdr, sizeof(host_hdr), "%s:%u", host,
                 (unsigned)port);

    memset(&hints, 0, sizeof(hints));
    hints.ai_family = AF_INET;
    hints.ai_socktype = SOCK_STREAM;
    rc = getaddrinfo(host, NULL, &hints, &ai);
    if (rc != 0)
    {
        fprintf(stderr, "wget: %s: %s\n", host, gai_strerror(rc));
        return (rc == EAI_NONAME || rc == EAI_FAMILY || rc == EAI_SERVICE)
                   ? -2
                   : -1;
    }

    for (p = ai; p != NULL; p = p->ai_next)
    {
        struct sockaddr_in *sa = (struct sockaddr_in *)p->ai_addr;
        char ipbuf[16];

        sa->sin_port = htons(port);
        ip_str(ntohl(sa->sin_addr.s_addr), ipbuf);
        fprintf(stderr, "wget: connecting %s (%s:%u)\n", host, ipbuf,
                (unsigned)port);
        fd = socket(p->ai_family, p->ai_socktype | SOCK_NONBLOCK,
                    p->ai_protocol);
        if (fd < 0)
            continue;
        if (connect(fd, p->ai_addr, p->ai_addrlen) == 0)
            break;
        connect_errno = errno;
        fprintf(stderr, "wget: connect failed errno=%d\n", errno);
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

    if (use_tls)
    {
        int e;

        fprintf(stderr, "wget: TLS handshake with %s:%u\n", host,
                (unsigned)port);
        tls = tls_connect(fd, host, timeout_ms);
        if (tls == NULL)
        {
            e = errno;
            fprintf(stderr, "wget: TLS handshake failed errno=%d\n", e);
            close(fd);
            errno = e;
            return -2;
        }
    }

    req_len = snprintf(req, sizeof(req),
                       "GET %s HTTP/1.1\r\n"
                       "Host: %s\r\n"
                       "User-Agent: csos-wget/1.0\r\n"
                       "Accept: */*\r\n"
                       "Connection: close\r\n"
                       "\r\n",
                       path, host_hdr);
    if (req_len <= 0 || (size_t)req_len >= sizeof(req))
    {
        fprintf(stderr, "wget: request too long\n");
        close_conn(fd, tls);
        return -2;
    }
    if ((tls != NULL &&
         tls_write(tls, req, (size_t)req_len) != (ssize_t)req_len) ||
        (tls == NULL && send_all(fd, req, (size_t)req_len) != 0))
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

        fprintf(stderr, "wget: empty response\n");
        close_conn(fd, tls);
        errno = e;
        return -1;
    }
    status = parse_status(line);
    if (status < 0)
    {
        fprintf(stderr, "wget: bad HTTP response\n");
        close_conn(fd, tls);
        return -1;
    }
    fprintf(stderr, "wget: %s\n", line);

    for (;;)
    {
        rc = hr_getline(&reader, line, sizeof(line));
        if (rc < 0)
        {
            fprintf(stderr, "wget: bad response headers\n");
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

            while (*v == ' ' || *v == '\t')
                v++;
            if (loc != NULL && loc_cap > 0)
            {
                size_t n = strlen(v);

                if (n >= loc_cap)
                    n = loc_cap - 1;
                memcpy(loc, v, n);
                loc[n] = '\0';
            }
        }
    }

    if (is_redirect_status(status) && loc != NULL && loc[0] != '\0')
    {
        close_conn(fd, tls);
        return 1;
    }

    if (out_path != NULL && strcmp(out_path, "-") != 0)
    {
        out_fd = open(out_path, O_WRONLY | O_CREAT | O_TRUNC, 0644);
        if (out_fd < 0)
        {
            fprintf(stderr, "wget: cannot open %s errno=%d\n", out_path,
                    errno);
            close_conn(fd, tls);
            return -2;
        }
        out_is_file = 1;
    }

    if (read_body(&reader, chunked, content_length, out_fd) != 0)
    {
        fprintf(stderr, "wget: body read failed errno=%d\n", errno);
        if (out_is_file)
            close(out_fd);
        close_conn(fd, tls);
        return -1;
    }
    if (out_is_file)
        close(out_fd);
    close_conn(fd, tls);
    *status_out = status;
    return 0;
}

static void usage(void)
{
    fprintf(stderr,
            "usage: wget [-O file] [-T timeout_sec] [-t tries] "
            "http(s)://host[:port][/path]\n");
}

int main(int argc, char *argv[])
{
    char host[256];
    char path[512];
    char next_host[256];
    char next_path[512];
    uint16_t port = 80;
    uint16_t next_port = 80;
    int use_tls = 0;
    int next_tls = 0;
    const char *url = NULL;
    const char *out_path = NULL;
    int timeout_ms = WGET_DEFAULT_TIMEOUT_MS;
    int tries = WGET_DEFAULT_TRIES;
    int redirects = 0;
    int argi;

    for (argi = 1; argi < argc; argi++)
    {
        const char *a = argv[argi];

        if (strcmp(a, "-O") == 0)
        {
            if (argi + 1 >= argc)
            {
                usage();
                exit(1);
            }
            out_path = argv[++argi];
        }
        else if (strncmp(a, "-O", 2) == 0 && a[2] != '\0')
        {
            out_path = a + 2;
        }
        else if (strcmp(a, "-T") == 0)
        {
            unsigned long v;

            if (argi + 1 >= argc ||
                parse_size(argv[++argi], &v) != 0 || v == 0 ||
                v > 120)
            {
                fprintf(stderr, "wget: bad timeout\n");
                exit(1);
            }
            timeout_ms = (int)(v * 1000u);
        }
        else if (strcmp(a, "-t") == 0)
        {
            unsigned long v;

            if (argi + 1 >= argc ||
                parse_size(argv[++argi], &v) != 0 || v == 0 || v > 10)
            {
                fprintf(stderr, "wget: bad tries\n");
                exit(1);
            }
            tries = (int)v;
        }
        else if (a[0] == '-')
        {
            usage();
            exit(1);
        }
        else if (url == NULL)
        {
            url = a;
        }
        else
        {
            usage();
            exit(1);
        }
    }
    if (url == NULL)
    {
        usage();
        exit(1);
    }
    if (parse_url(url, host, sizeof(host), &port, path, sizeof(path),
                  &use_tls) != 0)
        exit(1);

    for (;;)
    {
        int attempt;
        int result = -1;
        int status = 0;
        char loc[512];

        for (attempt = 1; attempt <= tries; attempt++)
        {
            result = http_fetch_once(host, port, use_tls, path, timeout_ms,
                                     out_path, loc, sizeof(loc), &status);
            if (result == 0)
                break;
            if (result == 1 || result == -2)
                break;
            fprintf(stderr, "wget: try %d/%d failed\n", attempt, tries);
            if (attempt < tries)
                sleep(200);
        }
        if (result == -2)
            exit(1);
        if (result < 0)
        {
            fprintf(stderr, "wget: giving up after %d tries\n", tries);
            exit(1);
        }
        if (result == 1)
        {
            if (redirects >= WGET_MAX_REDIRECTS)
            {
                fprintf(stderr, "wget: too many redirects\n");
                exit(1);
            }
            redirects++;
            strcpy(next_host, host);
            strcpy(next_path, path);
            next_port = port;
            next_tls = use_tls;
            if (apply_redirect(next_host, sizeof(next_host), &next_port,
                               next_path, sizeof(next_path), &next_tls,
                               loc) != 0)
            {
                fprintf(stderr, "wget: bad redirect '%s'\n", loc);
                exit(1);
            }
            strcpy(host, next_host);
            strcpy(path, next_path);
            port = next_port;
            use_tls = next_tls;
            fprintf(stderr, "wget: redirect %d -> %s://%s:%u%s\n",
                    redirects, use_tls ? "https" : "http", host,
                    (unsigned)port, path);
            continue;
        }
        exit((status >= 200 && status < 300) ? 0 : 1);
    }
    return 0;
}
