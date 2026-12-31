#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <errno.h>
#include <pwd.h>
#include <grp.h>
#include <sys/stat.h>
#include <userdb.h>
#include "userutil.h"

static void usage(void)
{
    fprintf(stderr,
            "usage: useradd [-u uid] [-g gid] [-G groups] [-d home] [-s shell] [-c gecos] name\n");
}

static int ensure_dir(const char *path, mode_t mode)
{
    if (mkdir(path, mode) == 0 || errno == EEXIST)
        return 0;
    return -1;
}

static int add_groups(const char *user, const char *csv)
{
    char buf[512];
    char *p;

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
                fprintf(stderr, "useradd: group '%s' does not exist\n", p);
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

int main(int argc, char *argv[])
{
    const char *name = NULL;
    const char *home = NULL;
    const char *shell = "/bin/sh";
    const char *gecos = "";
    const char *groups = NULL;
    const char *gid_arg = NULL;
    uid_t uid = 0;
    gid_t gid = 0;
    int have_uid = 0;
    char homebuf[256];
    int i;
    int created_group = 0;
    char group_name[128];

    for (i = 1; i < argc; i++)
    {
        if (strcmp(argv[i], "-u") == 0 && i + 1 < argc)
        {
            if (user_parse_u32(argv[++i], (unsigned int *)&uid) != 0)
            {
                fprintf(stderr, "useradd: invalid uid '%s'\n", argv[i]);
                return 2;
            }
            have_uid = 1;
        }
        else if (strcmp(argv[i], "-g") == 0 && i + 1 < argc)
            gid_arg = argv[++i];
        else if (strcmp(argv[i], "-G") == 0 && i + 1 < argc)
            groups = argv[++i];
        else if (strcmp(argv[i], "-d") == 0 && i + 1 < argc)
            home = argv[++i];
        else if (strcmp(argv[i], "-s") == 0 && i + 1 < argc)
            shell = argv[++i];
        else if (strcmp(argv[i], "-c") == 0 && i + 1 < argc)
            gecos = argv[++i];
        else if (strcmp(argv[i], "-m") == 0 || strcmp(argv[i], "-N") == 0 ||
                 strcmp(argv[i], "-M") == 0)
            continue;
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
        fprintf(stderr, "useradd: permission denied\n");
        return 1;
    }
    if (name[0] == '\0' || strchr(name, ':') != NULL || strchr(name, '/') != NULL)
    {
        fprintf(stderr, "useradd: invalid user name\n");
        return 1;
    }
    if (getpwnam(name) != NULL)
    {
        fprintf(stderr, "useradd: user '%s' already exists\n", name);
        return 1;
    }
    if (!have_uid)
        uid = userdb_next_uid();
    else if (getpwuid(uid) != NULL)
    {
        fprintf(stderr, "useradd: uid %u already exists\n", (unsigned)uid);
        return 1;
    }
    if (gid_arg != NULL)
    {
        if (user_lookup_gid(gid_arg, &gid) != 0)
        {
            fprintf(stderr, "useradd: group '%s' does not exist\n", gid_arg);
            return 1;
        }
    }
    else if (getgrnam(name) != NULL)
    {
        gid = getgrnam(name)->gr_gid;
    }
    else
    {
        gid = userdb_next_gid();
        strncpy(group_name, name, sizeof(group_name) - 1);
        group_name[sizeof(group_name) - 1] = '\0';
        if (userdb_add_group(group_name, gid, "") != 0)
        {
            fprintf(stderr, "useradd: failed to create group '%s'\n", name);
            return 1;
        }
        created_group = 1;
    }
    if (home == NULL)
    {
        snprintf(homebuf, sizeof(homebuf), "/home/%s", name);
        home = homebuf;
    }
    if (userdb_add_user(name, uid, gid, gecos, home, shell, "!") != 0)
    {
        fprintf(stderr, "useradd: failed to add user (%s)\n", strerror(errno));
        if (created_group)
            (void)userdb_del_group(group_name);
        return 1;
    }
    if (add_groups(name, groups) != 0)
    {
        (void)userdb_del_user(name);
        if (created_group)
            (void)userdb_del_group(group_name);
        return 1;
    }
    (void)ensure_dir("/home", 0755);
    if (ensure_dir(home, 0755) != 0)
    {
        fprintf(stderr, "useradd: warning: cannot create home '%s'\n", home);
    }
    else
    {
        (void)chown(home, uid, gid);
    }
    return 0;
}
