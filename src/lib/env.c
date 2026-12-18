#include <stddef.h>
#include <errno.h>
#include <string.h>
#include "stdlib.h"

char **environ;

/* Pointer to the most recent environment array allocated by us.  The very
   first environ array lives on the process stack and must never be freed. */
static char **env_allocated;

static size_t env_count(void)
{
    size_t n = 0;

    if (environ == NULL)
        return 0;
    while (environ[n] != NULL)
        n++;
    return n;
}

static int env_match(const char *entry, const char *name, size_t nlen)
{
    if (entry == NULL)
        return 0;
    return strncmp(entry, name, nlen) == 0 && entry[nlen] == '=';
}

static void env_install(char **newenv)
{
    if (env_allocated != NULL && env_allocated != environ)
        free(env_allocated);
    environ = newenv;
    env_allocated = newenv;
}

char *getenv(const char *name)
{
    char **e;
    size_t i;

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

int setenv(const char *name, const char *value, int overwrite)
{
    size_t nlen;
    size_t vlen;
    size_t count;
    size_t i;
    size_t out = 0;
    int found = 0;
    char *entry;
    char **newenv;

    if (name == NULL || value == NULL || name[0] == '\0' ||
        strchr(name, '=') != NULL)
    {
        errno = EINVAL;
        return -1;
    }

    nlen = strlen(name);
    count = env_count();
    for (i = 0; i < count; i++)
    {
        if (env_match(environ[i], name, nlen))
        {
            found = 1;
            break;
        }
    }
    if (found && !overwrite)
        return 0;

    vlen = strlen(value);
    entry = (char *)malloc(nlen + 1 + vlen + 1);
    if (entry == NULL)
    {
        errno = ENOMEM;
        return -1;
    }
    memcpy(entry, name, nlen);
    entry[nlen] = '=';
    memcpy(entry + nlen + 1, value, vlen + 1);

    newenv = (char **)malloc((count + 2) * sizeof(char *));
    if (newenv == NULL)
    {
        free(entry);
        errno = ENOMEM;
        return -1;
    }

    {
        int replaced = 0;

        for (i = 0; i < count; i++)
        {
            if (env_match(environ[i], name, nlen))
            {
                if (!replaced)
                {
                    newenv[out++] = entry;
                    replaced = 1;
                }
            }
            else
            {
                newenv[out++] = environ[i];
            }
        }
        if (!replaced && !found)
            newenv[out++] = entry;
    }
    newenv[out] = NULL;
    env_install(newenv);
    return 0;
}

int unsetenv(const char *name)
{
    size_t nlen;
    size_t count;
    size_t i;
    size_t out = 0;
    size_t removed = 0;
    char **newenv;

    if (name == NULL || name[0] == '\0' || strchr(name, '=') != NULL)
    {
        errno = EINVAL;
        return -1;
    }

    nlen = strlen(name);
    count = env_count();
    for (i = 0; i < count; i++)
    {
        if (env_match(environ[i], name, nlen))
            removed++;
    }
    if (removed == 0)
        return 0;

    newenv = (char **)malloc((count - removed + 1) * sizeof(char *));
    if (newenv == NULL)
    {
        errno = ENOMEM;
        return -1;
    }
    for (i = 0; i < count; i++)
    {
        if (!env_match(environ[i], name, nlen))
            newenv[out++] = environ[i];
    }
    newenv[out] = NULL;
    env_install(newenv);
    return 0;
}

int putenv(char *string)
{
    const char *eq;
    size_t nlen;
    size_t count;
    size_t i;
    size_t out = 0;
    int found = 0;
    char **newenv;

    if (string == NULL)
    {
        errno = EINVAL;
        return -1;
    }
    eq = strchr(string, '=');
    if (eq == NULL || eq == string)
    {
        errno = EINVAL;
        return -1;
    }

    nlen = (size_t)(eq - string);
    count = env_count();
    for (i = 0; i < count; i++)
    {
        if (env_match(environ[i], string, nlen))
        {
            found = 1;
            break;
        }
    }

    newenv = (char **)malloc((count + 2) * sizeof(char *));
    if (newenv == NULL)
    {
        errno = ENOMEM;
        return -1;
    }
    {
        int replaced = 0;

        for (i = 0; i < count; i++)
        {
            if (env_match(environ[i], string, nlen))
            {
                if (!replaced)
                {
                    newenv[out++] = string;
                    replaced = 1;
                }
            }
            else
            {
                newenv[out++] = environ[i];
            }
        }
        if (!replaced && !found)
            newenv[out++] = string;
    }
    newenv[out] = NULL;
    env_install(newenv);
    return 0;
}
