#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <pwd.h>
#include <grp.h>

static void print_uid(const char *label, uid_t uid)
{
    struct passwd *pw = getpwuid(uid);

    if (pw != NULL)
        printf("%s=%u(%s)", label, (unsigned)uid, pw->pw_name);
    else
        printf("%s=%u", label, (unsigned)uid);
}

static void print_gid(const char *label, gid_t gid)
{
    struct group *gr = getgrgid(gid);

    if (gr != NULL)
        printf("%s=%u(%s)", label, (unsigned)gid, gr->gr_name);
    else
        printf("%s=%u", label, (unsigned)gid);
}

static void print_groups(const gid_t *gids, int count)
{
    int i;

    fputs(" groups=", stdout);
    for (i = 0; i < count; i++)
    {
        struct group *gr = getgrgid(gids[i]);

        if (i > 0)
            putchar(',');
        if (gr != NULL)
            printf("%u(%s)", (unsigned)gids[i], gr->gr_name);
        else
            printf("%u", (unsigned)gids[i]);
    }
}

int main(int argc, char *argv[])
{
    if (argc > 2)
    {
        fprintf(stderr, "usage: id [user]\n");
        return 2;
    }
    if (argc == 2)
    {
        struct passwd *pw = getpwnam(argv[1]);
        gid_t gids[NGROUPS_MAX];
        int n = NGROUPS_MAX;

        if (pw == NULL)
        {
            fprintf(stderr, "id: '%s': no such user\n", argv[1]);
            return 1;
        }
        print_uid("uid", pw->pw_uid);
        putchar(' ');
        print_gid("gid", pw->pw_gid);
        if (getgrouplist(pw->pw_name, pw->pw_gid, gids, &n) < 0)
            n = 0;
        print_groups(gids, n);
        putchar('\n');
        return 0;
    }
    else
    {
        gid_t gids[NGROUPS_MAX];
        int n = getgroups(NGROUPS_MAX, gids);

        print_uid("uid", getuid());
        if (geteuid() != getuid())
        {
            putchar(' ');
            print_uid("euid", geteuid());
        }
        putchar(' ');
        print_gid("gid", getgid());
        if (getegid() != getgid())
        {
            putchar(' ');
            print_gid("egid", getegid());
        }
        if (n < 0)
            n = 0;
        print_groups(gids, n);
        putchar('\n');
    }
    return 0;
}
