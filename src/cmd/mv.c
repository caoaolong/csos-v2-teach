#include <unistd.h>
#include <stdio.h>
#include <errno.h>
#include <string.h>


#define MV_PATH_MAX 256

/* mv <src> <dst>：
 * dst 是目录时把 src 的末段拼到 dst 后面（mv /a/b /dir -> /dir/b）；
 * 同名覆盖不做——目标已存在就报错，避免实现半吊子的原子替换。 */
int main(int argc, char *argv[])
{
    const char *src;
    const char *dst;
    char target[MV_PATH_MAX];
    struct stat st;
    const char *leaf;
    const char *p;
    unsigned long n;

    if (argc != 3)
    {
        printf("usage: mv <src> <dst>\n");
        exit(1);
    }
    src = argv[1];
    dst = argv[2];

    if (stat(dst, &st) == 0 && S_ISDIR(st.st_mode))
    {
        leaf = src;
        for (p = src; *p != '\0'; p++)
            if (*p == '/')
                leaf = p + 1;
        if (*leaf == '\0')
        {
            printf("mv: %s: bad source name\n", src);
            exit(1);
        }
        n = strlen(dst);
        if (n + 1 + strlen(leaf) + 1 > MV_PATH_MAX)
        {
            printf("mv: path too long\n");
            exit(1);
        }
        strcpy(target, dst);
        if (n > 0 && target[n - 1] != '/')
            strcat(target, "/");
        strcat(target, leaf);
        dst = target;
    }

    if (rename(src, dst) != 0)
    {
        if (errno == ENOENT)
            printf("mv: %s: no such file or directory\n", src);
        else if (errno == EEXIST)
            printf("mv: %s: target exists\n", dst);
        else if (errno == EBUSY)
            printf("mv: %s: file is in use\n", src);
        else if (errno == ENOTSUP)
            printf("mv: cross-mount or read-only fs\n");
        else
            printf("mv: failed (%d)\n", errno);
        exit(1);
    }
    exit(0);
}
