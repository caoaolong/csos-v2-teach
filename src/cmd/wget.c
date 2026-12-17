#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include <errno.h>
#include <unistd.h>
#include <sys/socket.h>
#include <netdb.h>
#include "netutil.h"

#define WGET_READER_BUF 1024u
#define WGET_BODY_BUF 2048u

typedef struct http_reader
{
    int fd;
    uint8_t buf[WGET_READER_BUF];
    size_t pos;
    size_t len;
} http_reader_t;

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
    for (;;)
    {
        ssize_t n = recv(r->fd, r->buf, sizeof(r->buf), 0);

        if (n < 0)
        {
            if (errno == EINTR)
                continue;
            return -1;
        }
        if (n == 0)
            return 0;
        r->pos = 0;
        r->len = (size_t)n;
        return 1;
    }
}

/* 返回 1=读到字节，0=EOF，-1=错误 */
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

/* 读取最多 cap 字节；got 返回实际读取数 */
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

/* 返回 1=读到一行，0=EOF，-1=错误或行过长 */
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
                     uint16_t *port, char *path, size_t path_cap)
{
    const char *p = url;
    const char *hs;
    size_t hlen;
    unsigned long port_v = 80;
    size_t plen;

    if (strncmp(p, "http://", 7) != 0)
    {
        fprintf(stderr, "wget: only http:// URLs are supported\n");
        return -1;
    }
    p += 7;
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
    int code = 0;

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

static int read_chunked_body(http_reader_t *r)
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
            /* 消费 trailer 直到空行 */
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
            if (write_all(STDOUT_FILENO, out, got) != 0)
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

int main(int argc, char *argv[])
{
    char host[256];
    char path[512];
    char host_hdr[300];
    char req[1536];
    uint16_t port = 80;
    struct addrinfo hints;
    struct addrinfo *ai = NULL;
    struct addrinfo *p;
    int fd = -1;
    int rc;
    int status = 0;
    int chunked = 0;
    long content_length = -1;
    char line[1024];
    http_reader_t reader;
    uint8_t body[WGET_BODY_BUF];
    int req_len;

    if (argc != 2)
    {
        fprintf(stderr, "usage: wget http://host[:port][/path]\n");
        exit(1);
    }
    if (parse_url(argv[1], host, sizeof(host), &port, path,
                  sizeof(path)) != 0)
        exit(1);

    if (port == 80)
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
        exit(1);
    }

    for (p = ai; p != NULL; p = p->ai_next)
    {
        struct sockaddr_in *sa = (struct sockaddr_in *)p->ai_addr;
        char ipbuf[16];

        sa->sin_port = htons(port);
        ip_str(ntohl(sa->sin_addr.s_addr), ipbuf);
        fprintf(stderr, "wget: connecting %s (%s:%u)\n", host, ipbuf,
                (unsigned)port);
        fd = socket(p->ai_family, p->ai_socktype, p->ai_protocol);
        if (fd < 0)
            continue;
        if (connect(fd, p->ai_addr, p->ai_addrlen) == 0)
            break;
        fprintf(stderr, "wget: connect failed errno=%d\n", errno);
        close(fd);
        fd = -1;
    }
    freeaddrinfo(ai);
    if (fd < 0)
    {
        fprintf(stderr, "wget: failed to connect %s\n", host);
        exit(1);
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
        close(fd);
        exit(1);
    }
    if (send_all(fd, req, (size_t)req_len) != 0)
    {
        fprintf(stderr, "wget: send failed errno=%d\n", errno);
        close(fd);
        exit(1);
    }

    memset(&reader, 0, sizeof(reader));
    reader.fd = fd;
    rc = hr_getline(&reader, line, sizeof(line));
    if (rc <= 0)
    {
        fprintf(stderr, "wget: empty response\n");
        close(fd);
        exit(1);
    }
    status = parse_status(line);
    if (status < 0)
    {
        fprintf(stderr, "wget: bad HTTP response\n");
        close(fd);
        exit(1);
    }
    fprintf(stderr, "wget: %s\n", line);

    for (;;)
    {
        rc = hr_getline(&reader, line, sizeof(line));
        if (rc < 0)
        {
            fprintf(stderr, "wget: bad response headers\n");
            close(fd);
            exit(1);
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
    }

    if (chunked)
    {
        if (read_chunked_body(&reader) != 0)
        {
            fprintf(stderr, "wget: chunked body read failed\n");
            close(fd);
            exit(1);
        }
    }
    else if (content_length >= 0)
    {
        unsigned long rem = (unsigned long)content_length;

        while (rem > 0)
        {
            size_t want = rem > sizeof(body) ? sizeof(body) : (size_t)rem;
            size_t got = 0;

            if (hr_read(&reader, body, want, &got) != 0)
            {
                fprintf(stderr, "wget: body read failed errno=%d\n", errno);
                close(fd);
                exit(1);
            }
            if (got == 0)
                break;
            if (write_all(STDOUT_FILENO, body, got) != 0)
            {
                fprintf(stderr, "wget: write failed\n");
                close(fd);
                exit(1);
            }
            rem -= got;
        }
    }
    else
    {
        for (;;)
        {
            size_t got = 0;

            if (hr_read(&reader, body, sizeof(body), &got) != 0)
            {
                fprintf(stderr, "wget: body read failed errno=%d\n", errno);
                close(fd);
                exit(1);
            }
            if (got == 0)
                break;
            if (write_all(STDOUT_FILENO, body, got) != 0)
            {
                fprintf(stderr, "wget: write failed\n");
                close(fd);
                exit(1);
            }
        }
    }

    close(fd);
    exit((status >= 200 && status < 300) ? 0 : 1);
    return 0;
}
