#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <errno.h>
#include <pwd.h>
#include <grp.h>
#include <userdb.h>
#include "userutil.h"

static void usage(void)
{
    fprintf(stderr,
            "usage: usermod [-aG groups] [-G groups] [-d home] [-s shell] [-c gecos] [-g gid] [-u uid] [-l newname] user\n");
}

static int apply_groups(const char *user, const char *csv, int append)
{
    char buf[512];
    char *p;

    if (append)
    {
        if (csv == NULL || csv[0] == '\0')
            return 0;
        strncpy(buf, csv, sizeof(buf) - 1);
        buf[sizeof(buf) - 1] = '\0';
        p = buf;
        while (*p != '\0')
        {
            char *comma = strchr(p, ',');

            if (comma != NULL)
                *comma = '\0';
            if (*p != '\0')
            {
                if (getgrnam(p) == NULL)
                {
                    fprintf(stderr, "usermod: group '%s' does not exist\n", p);
                    return -1;
                }
                if (userdb_add_user_to_group(user, p) != 0)
                    return -1;
            }
            if (comma == NULL)
                break;
            p = comma + 1;
        }
        return 0;
    }
    if (csv != NULL && csv[0] != '\0')
    {
        strncpy(buf, csv, sizeof(buf) - 1);
        buf[sizeof(buf) - 1] = '\0';
        p = buf;
        while (*p != '\0')
        {
            char *comma = strchr(p, ',');

            if (comma != NULL)
                *comma = '\0';
            if (*p != '\0' && getgrnam(p) == NULL)
            {
                fprintf(stderr, "usermod: group '%s' does not exist\n", p);
                return -1;
            }
            if (comma == NULL)
                break;
            p = comma + 1;
        }
    }
    return userdb_set_user_groups(user, csv);
}

int main(int argc, char *argv[])
{
    const char *name = NULL;
    const char *append_groups = NULL;
    const char *set_groups = NULL;
    const char *new_home = NULL;
    const char *new_shell = NULL;
    const char *new_gecos = NULL;
    const char *new_gid = NULL;
    const char *new_uid = NULL;
    const char *new_name = NULL;
    int i;
    struct passwd *pw;

    for (i = 1; i < argc; i++)
    {
        if ((strcmp(argv[i], "-aG") == 0 || strcmp(argv[i], "-a") == 0) &&
            i + 1 < argc)
        {
            if (strcmp(argv[i], "-a") == 0 && i + 2 < argc &&
                strcmp(argv[i + 1], "-G") == 0)
                i++;
            append_groups = argv[++i];
        }
        else if (strcmp(argv[i], "-G") == 0 && i + 1 < argc)
            set_groups = argv[++i];
        else if (strcmp(argv[i], "-d") == 0 && i + 1 < argc)
            new_home = argv[++i];
        else if (strcmp(argv[i], "-s") == 0 && i + 1 < argc)
            new_shell = argv[++i];
        else if (strcmp(argv[i], "-c") == 0 && i + 1 < argc)
            new_gecos = argv[++i];
        else if (strcmp(argv[i], "-g") == 0 && i + 1 < argc)
            new_gid = argv[++i];
        else if (strcmp(argv[i], "-u") == 0 && i + 1 < argc)
            new_uid = argv[++i];
        else if (strcmp(argv[i], "-l") == 0 && i + 1 < argc)
            new_name = argv[++i];
        else if (strcmp(argv[i], "-h") == 0 || strcmp(argv[i], "--help") == 0)
        {
            usage();
            return 0;
        }
        else if (argv[i][0] == '-')
        {
            usage();
            return 2;
        }
        else if (name == NULL)
            name = argv[i];
        else
        {
            usage();
            return 2;
        }
    }
    if (name == NULL)
    {
        usage();
        return 2;
    }
    if (geteuid() != 0)
    {
        fprintf(stderr, "usermod: permission denied\n");
        return 1;
    }
    pw = getpwnam(name);
    if (pw == NULL)
    {
        fprintf(stderr, "usermod: user '%s' does not exist\n", name);
        return 1;
    }
    if (new_uid != NULL)
    {
        unsigned int v;

        if (user_parse_u32(new_uid, &v) != 0)
        {
            fprintf(stderr, "usermod: invalid uid '%s'\n", new_uid);
            return 2;
        }
        if ((uid_t)v != pw->pw_uid && getpwuid((uid_t)v) != NULL)
        {
            fprintf(stderr, "usermod: uid %u already exists\n", v);
            return 1;
        }
        if (userdb_passwd_field(name, 2, new_uid) != 0)
            return 1;
    }
    if (new_gid != NULL)
    {
        gid_t g;

        if (user_lookup_gid(new_gid, &g) != 0)
        {
            fprintf(stderr, "usermod: group '%s' does not exist\n", new_gid);
            return 1;
        }
        if (userdb_passwd_field(name, 3, new_gid) != 0)
            return 1;
    }
    if (new_gecos != NULL && userdb_passwd_field(name, 4, new_gecos) != 0)
        return 1;
    if (new_home != NULL && userdb_passwd_field(name, 5, new_home) != 0)
        return 1;
    if (new_shell != NULL && userdb_passwd_field(name, 6, new_shell) != 0)
        return 1;
    if (append_groups != NULL && apply_groups(name, append_groups, 1) != 0)
        return 1;
    if (set_groups != NULL && apply_groups(name, set_groups, 0) != 0)
        return 1;
    if (new_name != NULL)
    {
        if (getpwnam(new_name) != NULL)
        {
            fprintf(stderr, "usermod: user '%s' already exists\n", new_name);
            return 1;
        }
        if (userdb_passwd_rename(name, new_name) != 0)
        {
            fprintf(stderr, "usermod: failed to rename user\n");
            return 1;
        }
    }
    return 0;
}
