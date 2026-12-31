#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <grp.h>
#include <userdb.h>
#include "userutil.h"

int main(int argc, char *argv[])
{
    const char *name = NULL;
    gid_t gid = 0;
    int have_gid = 0;
    int i;

    for (i = 1; i < argc; i++)
    {
        if (strcmp(argv[i], "-g") == 0 && i + 1 < argc)
        {
            unsigned int v;

            if (user_parse_u32(argv[++i], &v) != 0)
            {
                fprintf(stderr, "groupadd: invalid gid '%s'\n", argv[i]);
                return 2;
            }
            gid = (gid_t)v;
            have_gid = 1;
        }
        else if (strcmp(argv[i], "-h") == 0 || strcmp(argv[i], "--help") == 0)
        {
            fprintf(stderr, "usage: groupadd [-g gid] group\n");
            return 0;
        }
        else if (argv[i][0] == '-')
        {
            fprintf(stderr, "usage: groupadd [-g gid] group\n");
            return 2;
        }
        else if (name == NULL)
            name = argv[i];
        else
        {
            fprintf(stderr, "usage: groupadd [-g gid] group\n");
            return 2;
        }
    }
    if (name == NULL)
    {
        fprintf(stderr, "usage: groupadd [-g gid] group\n");
        return 2;
    }
    if (geteuid() != 0)
    {
        fprintf(stderr, "groupadd: permission denied\n");
        return 1;
    }
    if (name[0] == '\0' || strchr(name, ':') != NULL || strchr(name, '/') != NULL)
    {
        fprintf(stderr, "groupadd: invalid group name\n");
        return 1;
    }
    if (!have_gid)
        gid = userdb_next_gid();
    else if (getgrgid(gid) != NULL)
    {
        fprintf(stderr, "groupadd: gid %u already exists\n", (unsigned)gid);
        return 1;
    }
    if (userdb_add_group(name, gid, "") != 0)
    {
        fprintf(stderr, "groupadd: failed to add group '%s'\n", name);
        return 1;
    }
    return 0;
}
