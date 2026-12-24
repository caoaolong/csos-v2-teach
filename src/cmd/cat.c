#include <unistd.h>
#include <stdio.h>
#include <errno.h>
#include <string.h>
#include <stdint.h>


static uint8_t g_buf[512];

static int cat_fd(int fd)
{
    long n;

    for (;;)
    {
        unsigned long off = 0;

        n = read(fd, g_buf, sizeof(g_buf));
        if (n == 0)
            break;
        if (n < 0)
        {
            if (errno == EINTR)
                continue;
            printf("cat: read failed\n");
            return -1;
        }
        while (off < (unsigned long)n)
        {
            long w = write(STDOUT_FILENO, g_buf + off,
                           (unsigned long)n - off);

            if (w <= 0)
            {
                if (w < 0 && errno == EINTR)
                    continue;
                return -1;
            }
            off += (unsigned long)w;
        }
    }
    return 0;
}

static int cat_one(const char *path)
{
    long fd = open(path, O_RDONLY);
    int rc;

    if (fd < 0)
    {
        if (errno == ENOENT)
            printf("cat: no such file\n");
        else
            printf("cat: open failed\n");
        return -1;
    }
    rc = cat_fd((int)fd);
    close((int)fd);
    return rc;
}

int main(int argc, char *argv[])
{
    int i;
    int bad = 0;

    if (argc < 2)
        exit(cat_fd(STDIN_FILENO) != 0);
    for (i = 1; i < argc; i++)
    {
        if (strcmp(argv[i], "-") == 0)
        {
            if (cat_fd(STDIN_FILENO) != 0)
                bad = 1;
        }
        else if (cat_one(argv[i]) != 0)
            bad = 1;
    }
    exit(bad);
}
