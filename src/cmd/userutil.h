#ifndef CSOS_CMD_USERUTIL_H
#define CSOS_CMD_USERUTIL_H

#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#include <errno.h>
#include <grp.h>
#include <pwd.h>

static int user_prompt_line(const char *prompt, char *buf, size_t cap)
{
    size_t n;

    if (prompt != NULL)
    {
        fputs(prompt, stderr);
        fflush(stderr);
    }
    if (fgets(buf, (int)cap, stdin) == NULL)
        return -1;
    n = strlen(buf);
    while (n > 0 && (buf[n - 1] == '\n' || buf[n - 1] == '\r'))
        buf[--n] = '\0';
    return 0;
}

static int user_parse_u32(const char *s, unsigned int *out)
{
    unsigned long v = 0;
    const char *p = s;

    if (s == NULL || *s == '\0')
        return -1;
    while (*p != '\0')
    {
        if (*p < '0' || *p > '9')
            return -1;
        v = v * 10UL + (unsigned long)(*p - '0');
        if (v > 0xFFFFFFFFUL)
            return -1;
        p++;
    }
    *out = (unsigned int)v;
    return 0;
}

static int user_lookup_uid(const char *s, uid_t *out)
{
    unsigned int v;
    struct passwd *pw;

    if (user_parse_u32(s, &v) == 0)
    {
        *out = (uid_t)v;
        return 0;
    }
    pw = getpwnam(s);
    if (pw == NULL)
        return -1;
    *out = pw->pw_uid;
    return 0;
}

static int user_lookup_gid(const char *s, gid_t *out)
{
    unsigned int v;
    struct group *gr;

    if (user_parse_u32(s, &v) == 0)
    {
        *out = (gid_t)v;
        return 0;
    }
    gr = getgrnam(s);
    if (gr == NULL)
        return -1;
    *out = gr->gr_gid;
    return 0;
}

#endif
