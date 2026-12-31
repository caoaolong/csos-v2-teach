#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <pwd.h>
#include <userdb.h>
#include "userutil.h"

static void usage(void)
{
    fprintf(stderr, "usage: passwd [user]\n");
}

int main(int argc, char *argv[])
{
    const char *target;
    char oldpw[128];
    char newpw[128];
    char confirm[128];
    char hash[160];
    struct passwd *pw;
    struct passwd *self;

    if (argc > 2)
    {
        usage();
        return 2;
    }
    if (argc == 2 && strcmp(argv[1], "-h") == 0)
    {
        usage();
        return 0;
    }
    self = getpwuid(getuid());
    target = argc == 2 ? argv[1] : (self != NULL ? self->pw_name : NULL);
    if (target == NULL)
    {
        fprintf(stderr, "passwd: cannot determine current user\n");
        return 1;
    }
    pw = getpwnam(target);
    if (pw == NULL)
    {
        fprintf(stderr, "passwd: unknown user '%s'\n", target);
        return 1;
    }
    if (getuid() != 0)
    {
        if (self == NULL || pw->pw_uid != self->pw_uid)
        {
            fprintf(stderr, "passwd: permission denied\n");
            return 1;
        }
        if (user_prompt_line("Current password: ", oldpw, sizeof(oldpw)) != 0 ||
            userdb_check_login(target, oldpw) != 0)
        {
            fprintf(stderr, "passwd: authentication failure\n");
            return 1;
        }
    }
    if (user_prompt_line("New password: ", newpw, sizeof(newpw)) != 0 ||
        user_prompt_line("Retype new password: ", confirm, sizeof(confirm)) != 0)
    {
        fprintf(stderr, "passwd: password input cancelled\n");
        return 1;
    }
    if (newpw[0] == '\0')
    {
        fprintf(stderr, "passwd: password cannot be empty\n");
        return 1;
    }
    if (strcmp(newpw, confirm) != 0)
    {
        fprintf(stderr, "passwd: passwords do not match\n");
        return 1;
    }
    if (userdb_hash_password(newpw, hash, sizeof(hash)) != 0 ||
        userdb_set_password(target, hash) != 0)
    {
        fprintf(stderr, "passwd: failed to update password (%s)\n",
                strerror(errno));
        return 1;
    }
    printf("passwd: password updated for %s\n", target);
    return 0;
}
