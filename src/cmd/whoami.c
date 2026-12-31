#include <stdio.h>
#include <unistd.h>
#include <pwd.h>

int main(int argc, char *argv[])
{
    struct passwd *pw;

    (void)argc;
    (void)argv;
    pw = getpwuid(geteuid());
    if (pw != NULL)
        printf("%s\n", pw->pw_name);
    else
        printf("%u\n", (unsigned)geteuid());
    return 0;
}
