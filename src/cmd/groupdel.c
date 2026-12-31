#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <grp.h>
#include <userdb.h>

static int group_is_primary_gid(gid_t gid)
{
    FILE *fp = fopen("/etc/passwd", "r");
    char line[512];

    if (fp == NULL)
        return 0;
    while (fgets(line, (int)sizeof(line), fp) != NULL)
    {
        char *f[7];
        int n = 1;
        char *p = line;

        f[0] = line;
        while (*p != '\0' && *p != '\n')
        {
            if (*p == ':')
            {
                if (n >= 7)
                    break;
                *p = '\0';
                f[n++] = p + 1;
            }
            p++;
        }
        if (n >= 4)
        {
            unsigned long g = strtoul(f[3], NULL, 10);

            if ((gid_t)g == gid)
            {
                fclose(fp);
                return 1;
            }
        }
    }
    fclose(fp);
    return 0;
}

int main(int argc, char *argv[])
{
    struct group *gr;

    if (argc != 2 || argv[1][0] == '-')
    {
        fprintf(stderr, "usage: groupdel group\n");
        return 2;
    }
    if (geteuid() != 0)
    {
        fprintf(stderr, "groupdel: permission denied\n");
        return 1;
    }
    gr = getgrnam(argv[1]);
    if (gr == NULL)
    {
        fprintf(stderr, "groupdel: group '%s' does not exist\n", argv[1]);
        return 1;
    }
    if (group_is_primary_gid(gr->gr_gid))
    {
        fprintf(stderr, "groupdel: cannot remove primary group of a user\n");
        return 1;
    }
    if (userdb_del_group(argv[1]) != 0)
    {
        fprintf(stderr, "groupdel: failed to remove group '%s'\n", argv[1]);
        return 1;
    }
    return 0;
}
