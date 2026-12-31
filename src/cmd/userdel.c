#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <errno.h>
#include <dirent.h>
#include <pwd.h>
#include <sys/stat.h>
#include <userdb.h>

static int remove_tree(const char *path)
{
    struct stat st;
    DIR *d;
    struct dirent *de;
    char child[512];

    if (lstat(path, &st) != 0)
        return -1;
    if (!S_ISDIR(st.st_mode))
        return unlink(path);
    d = opendir(path);
    if (d == NULL)
        return -1;
    while ((de = readdir(d)) != NULL)
    {
        if (strcmp(de->d_name, ".") == 0 || strcmp(de->d_name, "..") == 0)
            continue;
        snprintf(child, sizeof(child), "%s/%s", path, de->d_name);
        (void)remove_tree(child);
    }
    closedir(d);
    return rmdir(path);
}

int main(int argc, char *argv[])
{
    const char *name = NULL;
    int remove_home = 0;
    int i;
    struct passwd *pw;

    for (i = 1; i < argc; i++)
    {
        if (strcmp(argv[i], "-r") == 0)
            remove_home = 1;
        else if (strcmp(argv[i], "-h") == 0 || strcmp(argv[i], "--help") == 0)
        {
            fprintf(stderr, "usage: userdel [-r] user\n");
            return 0;
        }
        else if (argv[i][0] == '-')
        {
            fprintf(stderr, "usage: userdel [-r] user\n");
            return 2;
        }
        else if (name == NULL)
            name = argv[i];
        else
        {
            fprintf(stderr, "usage: userdel [-r] user\n");
            return 2;
        }
    }
    if (name == NULL)
    {
        fprintf(stderr, "usage: userdel [-r] user\n");
        return 2;
    }
    if (geteuid() != 0)
    {
        fprintf(stderr, "userdel: permission denied\n");
        return 1;
    }
    if (strcmp(name, "root") == 0)
    {
        fprintf(stderr, "userdel: refusing to remove root\n");
        return 1;
    }
    pw = getpwnam(name);
    if (pw == NULL)
    {
        fprintf(stderr, "userdel: user '%s' does not exist\n", name);
        return 1;
    }
    if (userdb_del_user(name) != 0)
    {
        fprintf(stderr, "userdel: failed to remove user '%s'\n", name);
        return 1;
    }
    (void)userdb_remove_user_from_groups(name);
    if (remove_home && pw->pw_dir != NULL && strcmp(pw->pw_dir, "/") != 0)
        (void)remove_tree(pw->pw_dir);
    return 0;
}
