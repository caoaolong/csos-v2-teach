#include <unistd.h>
#include <stdio.h>
#include <errno.h>
#include <string.h>


/* rm [-f] <path>...：-f 只吞 ENOENT，其余错误照报
 * 目录要删用 rmdir —— 与 Linux 一致，避免一条命令误删整棵树 */
int main(int argc, char *argv[])
{
    int force = 0;
    int start = 1;
    int i;
    int bad = 0;

    if (argc > 1 && strcmp(argv[1], "-f") == 0)
    {
        force = 1;
        start = 2;
    }
    if (start >= argc)
    {
        printf("usage: rm [-f] <path>...\n");
        exit(1);
    }

    for (i = start; i < argc; i++)
    {
        if (unlink(argv[i]) == 0)
            continue;
        if (force && errno == ENOENT)
            continue;
        if (errno == EISDIR)
            printf("rm: %s: is a directory (use rmdir)\n", argv[i]);
        else if (errno == EBUSY)
            printf("rm: %s: file is in use\n", argv[i]);
        else if (errno == ENOENT)
            printf("rm: %s: no such file\n", argv[i]);
        else if (errno == ENOTSUP)
            printf("rm: %s: fs is read-only\n", argv[i]);
        else
            printf("rm: %s: failed (%d)\n", argv[i], errno);
        bad = 1;
    }
    exit(bad);
}
