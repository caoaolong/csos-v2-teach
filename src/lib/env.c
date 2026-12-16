#include <stddef.h>
#include "stdlib.h"

char **environ;

char *getenv(const char *name)
{
    char **e;
    unsigned long i;

    if (name == NULL || name[0] == '\0')
        return NULL;
    for (i = 0; name[i] != '\0'; i++)
    {
        if (name[i] == '=')
            return NULL;
    }
    for (e = environ; e != NULL && *e != NULL; e++)
    {
        const char *s = *e;

        for (i = 0; name[i] != '\0'; i++)
        {
            if (s[i] != name[i])
                break;
        }
        if (name[i] == '\0' && s[i] == '=')
            return (char *)(s + i + 1);
    }
    return NULL;
}
