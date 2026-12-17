#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include <errno.h>
#include <unistd.h>
#include <fcntl.h>
#include "netutil.h"

#define HOSTS_PATH "/etc/hosts"
#define HOSTS_BUF_MAX 8192

static char g_in[HOSTS_BUF_MAX];
static char g_out[HOSTS_BUF_MAX];

static int read_hosts(void)
{
    int fd = open(HOSTS_PATH, O_RDONLY);
    int used = 0;

    if (fd < 0)
    {
        if (errno == ENOENT)
            return 0;
        return -1;
    }
    while (used < HOSTS_BUF_MAX - 1)
    {
        long r = read(fd, g_in + used, HOSTS_BUF_MAX - 1 - used);

        if (r < 0)
        {
            if (errno == EINTR)
                continue;
            close(fd);
            return -1;
        }
        if (r == 0)
            break;
        used += (int)r;
    }
    close(fd);
    g_in[used] = '\0';
    return used;
}

static int write_all_fd(int fd, const char *s, size_t n)
{
    size_t off = 0;

    while (off < n)
    {
        long r = write(fd, s + off, n - off);

        if (r < 0)
        {
            if (errno == EINTR)
                continue;
            return -1;
        }
        if (r == 0)
            return -1;
        off += (size_t)r;
    }
    return 0;
}

static int write_hosts(const char *s, size_t n)
{
    int fd = open(HOSTS_PATH, O_WRONLY | O_CREAT | O_TRUNC, 0644);
    int rc;

    if (fd < 0)
        return -1;
    rc = write_all_fd(fd, s, n);
    close(fd);
    return rc;
}

static int valid_name(const char *s)
{
    size_t i;
    size_t n = strlen(s);

    if (n == 0 || n >= 64)
        return 0;
    for (i = 0; i < n; i++)
    {
        char c = s[i];

        if (c <= ' ' || (unsigned char)c >= 127u || c == '#')
            return 0;
    }
    return 1;
}

static int line_has_name(const char *line, size_t len, const char *name)
{
    size_t nlen = strlen(name);
    size_t i = 0;
    int first = 1;

    while (i < len)
    {
        size_t start;
        size_t tlen;

        while (i < len && (line[i] == ' ' || line[i] == '\t' ||
                           line[i] == '\r'))
            i++;
        if (i >= len || line[i] == '#')
            break;
        start = i;
        while (i < len && line[i] != ' ' && line[i] != '\t' &&
               line[i] != '\r' && line[i] != '#')
            i++;
        tlen = i - start;
        if (first)
        {
            first = 0;
            continue;
        }
        if (tlen == nlen && memcmp(line + start, name, nlen) == 0)
            return 1;
    }
    return 0;
}

static int show_hosts(void)
{
    int n = read_hosts();

    if (n < 0)
    {
        printf("hosts: read failed errno=%d\n", errno);
        return 1;
    }
    if (n > 0)
        (void)write_all_fd(STDOUT_FILENO, g_in, (size_t)n);
    return 0;
}

int main(int argc, char *argv[])
{
    if (argc == 1 || (argc == 2 && strcmp(argv[1], "show") == 0))
        return show_hosts();

    if (argc >= 4 && strcmp(argv[1], "add") == 0)
    {
        uint32_t ip;
        char line[512];
        int n = read_hosts();
        int len = 0;
        int i;

        if (n < 0)
        {
            printf("hosts: read failed errno=%d\n", errno);
            return 1;
        }
        if (ip_parse(argv[2], &ip) != 0)
        {
            printf("hosts: bad ip '%s'\n", argv[2]);
            return 1;
        }
        ip_str(ip, line);
        len += (int)strlen(line);
        for (i = 3; i < argc; i++)
        {
            if (!valid_name(argv[i]))
            {
                printf("hosts: bad hostname '%s'\n", argv[i]);
                return 1;
            }
            line[len++] = ' ';
            memcpy(line + len, argv[i], strlen(argv[i]));
            len += (int)strlen(argv[i]);
        }
        line[len++] = '\n';
        if (n + len >= HOSTS_BUF_MAX)
        {
            printf("hosts: /etc/hosts too large\n");
            return 1;
        }
        memcpy(g_in + n, line, (size_t)len);
        n += len;
        g_in[n] = '\0';
        if (write_hosts(g_in, (size_t)n) != 0)
        {
            printf("hosts: write failed errno=%d\n", errno);
            return 1;
        }
        return 0;
    }

    if (argc == 3 && strcmp(argv[1], "del") == 0)
    {
        int n = read_hosts();
        int pos = 0;
        int out_len = 0;
        int removed = 0;

        if (n < 0)
        {
            printf("hosts: read failed errno=%d\n", errno);
            return 1;
        }
        while (pos < n)
        {
            int end = pos;

            while (end < n && g_in[end] != '\n')
                end++;
            if (end < n)
                end++;
            if (line_has_name(g_in + pos, (size_t)(end - pos), argv[2]))
            {
                removed = 1;
            }
            else
            {
                if (out_len + (end - pos) >= HOSTS_BUF_MAX)
                {
                    printf("hosts: /etc/hosts too large\n");
                    return 1;
                }
                memcpy(g_out + out_len, g_in + pos, (size_t)(end - pos));
                out_len += end - pos;
            }
            pos = end;
        }
        if (!removed)
        {
            printf("hosts: '%s' not found\n", argv[2]);
            return 1;
        }
        if (write_hosts(g_out, (size_t)out_len) != 0)
        {
            printf("hosts: write failed errno=%d\n", errno);
            return 1;
        }
        return 0;
    }

    printf("usage: hosts [show]\n"
           "       hosts add <ip> <name> [alias...]\n"
           "       hosts del <name>\n");
    return 1;
}
