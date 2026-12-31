#include <stdio.h>
#include <stdlib.h>
#include <unistd.h>
#include <pwd.h>
#include <grp.h>

static void print_group(gid_t gid)
{
    struct group *gr = getgrgid(gid);

    if (gr != NULL)
        printf("%s", gr->gr_name);
    else
        printf("%u", (unsigned)gid);
}

int main(int argc, char *argv[])
{
    gid_t gids[NGROUPS_MAX];
    int n, i;

    if (argc > 2)
    {
        fprintf(stderr, "usage: groups [user]\n");
        return 2;
    }
    if (argc == 2)
    {
        struct passwd *pw = getpwnam(argv[1]);

        if (pw == NULL)
        {
            fprintf(stderr, "groups: '%s': no such user\n", argv[1]);
            return 1;
        }
        n = NGROUPS_MAX;
        if (getgrouplist(pw->pw_name, pw->pw_gid, gids, &n) < 0)
        {
            fprintf(stderr, "groups: failed to read groups\n");
            return 1;
        }
    }
    else
    {
        n = getgroups(NGROUPS_MAX, gids);
        if (n < 0)
            n = 0;
        gids[n++] = getegid();
    }
    for (i = 0; i < n; i++)
    {
        if (i > 0)
            putchar(' ');
        print_group(gids[i]);
    }
    putchar('\n');
    return 0;
}
