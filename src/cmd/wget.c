#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include <errno.h>
#include <unistd.h>
#include <fcntl.h>
#include "http.h"

#define WGET_MAX_REDIRECTS 5
#define WGET_DEFAULT_TIMEOUT_MS 10000
#define WGET_DEFAULT_TRIES 3
#define WGET_DEFAULT_RETRY_DELAY_MS 200
#define WGET_USER_AGENT "csos-wget/1.0"

typedef struct wget_sink
{
    const char *out_path;
    int fd;
    int is_file;
} wget_sink_t;

static void wget_log(void *ctx, const char *msg)
{
    (void)ctx;
    fprintf(stderr, "wget: %s\n", msg);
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

static int wget_on_headers(void *ctx, const http_response_t *resp)
{
    wget_sink_t *s = (wget_sink_t *)ctx;

    (void)resp;
    if (s->is_file && s->fd >= 0)
    {
        close(s->fd);
        s->fd = -1;
        s->is_file = 0;
    }
    if (s->out_path != NULL && strcmp(s->out_path, "-") != 0)
    {
        s->fd = open(s->out_path, O_WRONLY | O_CREAT | O_TRUNC, 0644);
        if (s->fd < 0)
        {
            fprintf(stderr, "wget: cannot open %s errno=%d\n", s->out_path,
                    errno);
            return -1;
        }
        s->is_file = 1;
    }
    else
    {
        s->fd = STDOUT_FILENO;
        s->is_file = 0;
    }
    return 0;
}

static int wget_on_body(void *ctx, const uint8_t *data, size_t len)
{
    wget_sink_t *s = (wget_sink_t *)ctx;

    if (write_all(s->fd, data, len) != 0)
    {
        fprintf(stderr, "wget: write failed errno=%d\n", errno);
        return -1;
    }
    return 0;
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

static void usage(void)
{
    fprintf(stderr,
            "usage: wget [-O file] [-T timeout_sec] [-t tries] "
            "http(s)://host[:port][/path]\n");
}

int main(int argc, char *argv[])
{
    const char *url = NULL;
    const char *out_path = NULL;
    int timeout_ms = WGET_DEFAULT_TIMEOUT_MS;
    int tries = WGET_DEFAULT_TRIES;
    int argi;
    http_request_t req;
    http_response_t resp;
    wget_sink_t sink;
    int rc;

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

    sink.out_path = out_path;
    sink.fd = -1;
    sink.is_file = 0;

    memset(&req, 0, sizeof(req));
    req.url = url;
    req.user_agent = WGET_USER_AGENT;
    req.timeout_ms = timeout_ms;
    req.attempts = tries;
    req.max_redirects = WGET_MAX_REDIRECTS;
    req.retry_delay_ms = WGET_DEFAULT_RETRY_DELAY_MS;
    req.ctx = &sink;
    req.on_log = wget_log;
    req.on_headers = wget_on_headers;
    req.on_body = wget_on_body;

    rc = http_get(&req, &resp);
    if (sink.is_file && sink.fd >= 0)
        close(sink.fd);
    if (rc != 0)
        exit(1);
    exit((resp.status >= 200 && resp.status < 300) ? 0 : 1);
    return 0;
}
