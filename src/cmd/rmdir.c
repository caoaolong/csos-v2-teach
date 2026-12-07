#include <unistd.h>
#include <stdio.h>
#include <errno.h>


/* rmdir <dir>...：只删空目录；非空要先把里面的东西删掉 */
int main(int argc, char *argv[])
{
    int i;
    int bad = 0;

    if (argc < 2)
    {
        printf("usage: rmdir <dir>...\n");
        exit(1);
    }
    for (i = 1; i < argc; i++)
    {
        if (rmdir(argv[i]) == 0)
            continue;
        if (errno == ENOTEMPTY)
            printf("rmdir: %s: directory not empty\n", argv[i]);
        else if (errno == ENOENT)
            printf("rmdir: %s: no such directory\n", argv[i]);
        else if (errno == ENOTDIR)
            printf("rmdir: %s: not a directory\n", argv[i]);
        else if (errno == ENOTSUP)
            printf("rmdir: %s: fs is read-only\n", argv[i]);
        else if (errno == EBUSY)
            printf("rmdir: %s: in use\n", argv[i]);
        else
            printf("rmdir: %s: failed (%d)\n", argv[i], errno);
        bad = 1;
    }
    exit(bad);
}
