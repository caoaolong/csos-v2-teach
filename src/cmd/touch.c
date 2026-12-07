#include <unistd.h>
#include <stdio.h>
#include <errno.h>


/* touch <file>...：只保证文件存在（已存在则不动内容，不改时间戳） */
int main(int argc, char *argv[])
{
    int i;
    int bad = 0;

    if (argc < 2)
    {
        printf("usage: touch <file>...\n");
        exit(1);
    }
    for (i = 1; i < argc; i++)
    {
        long fd = open(argv[i], O_CREAT | O_WRONLY);

        if (fd >= 0)
        {
            close(fd);
            continue;
        }
        if (errno == EISDIR)
            printf("touch: %s: is a directory\n", argv[i]);
        else if (errno == ENOENT)
            printf("touch: %s: parent not found\n", argv[i]);
        else if (errno == ENOTSUP)
            printf("touch: %s: fs is read-only\n", argv[i]);
        else if (errno == ENOSPC)
            printf("touch: %s: disk full\n", argv[i]);
        else
            printf("touch: %s: failed (%d)\n", argv[i], errno);
        bad = 1;
    }
    exit(bad);
}
