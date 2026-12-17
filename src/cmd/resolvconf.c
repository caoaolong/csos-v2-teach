#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include <errno.h>
#include <unistd.h>
#include <fcntl.h>
#include "netutil.h"

#define RESOLV_PATH "/etc/resolv.conf"
#define RESOLV_BUF_MAX 1024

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

static int write_resolv(const char *s, size_t n)
{
    int fd = open(RESOLV_PATH, O_WRONLY | O_CREAT | O_TRUNC, 0644);
    int rc;

    if (fd < 0)
        return -1;
    rc = write_all_fd(fd, s, n);
    close(fd);
    return rc;
}

static int show_resolv(void)
{
    int fd = open(RESOLV_PATH, O_RDONLY);
    char buf[512];
    long n;

    if (fd < 0)
    {
        if (errno == ENOENT)
            return 0;
        printf("resolvconf: open failed errno=%d\n", errno);
        return 1;
    }
    while ((n = read(fd, buf, sizeof(buf))) > 0)
    {
        if (write_all_fd(STDOUT_FILENO, buf, (size_t)n) != 0)
            break;
    }
    close(fd);
    return 0;
}

int main(int argc, char *argv[])
{
    if (argc == 1 || (argc == 2 && strcmp(argv[1], "show") == 0))
        return show_resolv();

    if (argc >= 3 && strcmp(argv[1], "set") == 0 && argc <= 4)
    {
        char buf[128];
        int len = 0;
        int i;
        uint32_t ip;
        char ipbuf[16];

        for (i = 2; i < argc; i++)
        {
            if (ip_parse(argv[i], &ip) != 0)
            {
                printf("resolvconf: bad ip '%s'\n", argv[i]);
                return 1;
            }
            ip_str(ip, ipbuf);
            len += snprintf(buf + len, sizeof(buf) - (size_t)len,
                            "nameserver %s\n", ipbuf);
        }
        if (write_resolv(buf, (size_t)len) != 0)
        {
            printf("resolvconf: write failed errno=%d\n", errno);
            return 1;
        }
        return 0;
    }

    if (argc == 3 && strcmp(argv[1], "add") == 0)
    {
        uint32_t ip;
        char ipbuf[16];
        char line[64];
        char old[RESOLV_BUF_MAX];
        int fd;
        int used = 0;
        int len;

        if (ip_parse(argv[2], &ip) != 0)
        {
            printf("resolvconf: bad ip '%s'\n", argv[2]);
            return 1;
        }
        fd = open(RESOLV_PATH, O_RDONLY);
        if (fd >= 0)
        {
            while (used < (int)sizeof(old) - 1)
            {
                long r = read(fd, old + used,
                              (size_t)((int)sizeof(old) - 1 - used));

                if (r <= 0)
                    break;
                used += (int)r;
            }
            close(fd);
        }
        old[used] = '\0';
        ip_str(ip, ipbuf);
        len = snprintf(line, sizeof(line), "nameserver %s\n", ipbuf);
        if (used + len >= (int)sizeof(old))
        {
            printf("resolvconf: /etc/resolv.conf too large\n");
            return 1;
        }
        memcpy(old + used, line, (size_t)len);
        used += len;
        if (write_resolv(old, (size_t)used) != 0)
        {
            printf("resolvconf: write failed errno=%d\n", errno);
            return 1;
        }
        return 0;
    }

    if (argc == 2 && strcmp(argv[1], "clear") == 0)
    {
        if (write_resolv("", 0) != 0)
        {
            printf("resolvconf: write failed errno=%d\n", errno);
            return 1;
        }
        return 0;
    }

    printf("usage: resolvconf [show]\n"
           "       resolvconf set <ip> [ip2]\n"
           "       resolvconf add <ip>\n"
           "       resolvconf clear\n");
    return 1;
}
