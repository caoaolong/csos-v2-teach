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
    fprintf(stderr, "usage: su [-l] [-c command] [user]\n");
}

int main(int argc, char *argv[])
{
    const char *user = "root";
    const char *cmd = NULL;
    int login_shell = 0;
    int i;
    struct passwd *pw;
    char password[128];
    const char *shell;

    for (i = 1; i < argc; i++)
    {
        if (strcmp(argv[i], "-l") == 0 || strcmp(argv[i], "-") == 0)
            login_shell = 1;
        else if (strcmp(argv[i], "-c") == 0)
        {
            if (i + 1 >= argc)
            {
                usage();
                return 2;
            }
            cmd = argv[++i];
        }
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
        else
            user = argv[i];
    }
    pw = getpwnam(user);
    if (pw == NULL)
    {
        fprintf(stderr, "su: unknown user '%s'\n", user);
        return 1;
    }
    if (getuid() != 0 && pw->pw_uid != getuid())
    {
        if (user_prompt_line("Password: ", password, sizeof(password)) != 0 ||
            userdb_check_login(pw->pw_name, password) != 0)
        {
            fprintf(stderr, "su: Authentication failure\n");
            return 1;
        }
    }
    if (initgroups(pw->pw_name, pw->pw_gid) != 0)
    {
        fprintf(stderr, "su: initgroups failed (%s)\n", strerror(errno));
        return 1;
    }
    if (setgid(pw->pw_gid) != 0 || setuid(pw->pw_uid) != 0)
    {
        fprintf(stderr, "su: cannot switch user (%s)\n", strerror(errno));
        return 1;
    }
    setenv("HOME", pw->pw_dir != NULL ? pw->pw_dir : "/", 1);
    setenv("USER", pw->pw_name, 1);
    setenv("LOGNAME", pw->pw_name, 1);
    setenv("SHELL", pw->pw_shell != NULL ? pw->pw_shell : "/bin/sh", 1);
    if (pw->pw_dir != NULL && pw->pw_dir[0] != '\0')
        (void)chdir(pw->pw_dir);
    shell = (pw->pw_shell != NULL && pw->pw_shell[0] != '\0')
                ? pw->pw_shell : "/bin/sh";
    if (cmd != NULL)
    {
        execl(shell, shell, "-c", cmd, (char *)NULL);
    }
    else if (login_shell)
    {
        char arg0[128];

        snprintf(arg0, sizeof(arg0), "-%s",
                 strrchr(shell, '/') != NULL ? strrchr(shell, '/') + 1 : shell);
        execl(shell, arg0, (char *)NULL);
    }
    else
    {
        execl(shell, shell, (char *)NULL);
    }
    fprintf(stderr, "su: cannot execute %s (%s)\n", shell, strerror(errno));
    return 1;
}
