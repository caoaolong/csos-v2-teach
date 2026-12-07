#include <unistd.h>
#include <stdio.h>
#include <errno.h>


/* mkdir <dir>...：mode 目前由 FAT32 默认目录属性决定，仅保留 POSIX 形参 */
int main(int argc, char *argv[])
{
    int i;
    int bad = 0;

    if (argc < 2)
    {
        printf("usage: mkdir <dir>...\n");
        exit(1);
    }
    for (i = 1; i < argc; i++)
    {
        if (mkdir(argv[i], 0755) == 0)
            continue;
        if (errno == EEXIST)
            printf("mkdir: %s: already exists\n", argv[i]);
        else if (errno == ENOENT)
            printf("mkdir: %s: parent not found\n", argv[i]);
        else if (errno == ENOTSUP)
            printf("mkdir: %s: fs is read-only\n", argv[i]);
        else if (errno == ENOSPC)
            printf("mkdir: %s: disk full\n", argv[i]);
        else
            printf("mkdir: %s: failed (%d)\n", argv[i], errno);
        bad = 1;
    }
    exit(bad);
}
