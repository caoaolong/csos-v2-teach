#include <pwd.h>
#include <grp.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <errno.h>
#include <limits.h>
#include <stdint.h>
#include <unistd.h>

#define NSS_LINE_MAX 512
#define NSS_STATIC_PW_BUF 1024
#define NSS_STATIC_GR_BUF 2048
#define NSS_MAX_MEMBERS 64

static void nss_strip_eol(char *s)
{
    size_t n = strlen(s);

    while (n > 0 && (s[n - 1] == '\n' || s[n - 1] == '\r'))
        s[--n] = '\0';
}

/* 按 ':' 切分成恰好 max 个字段（保留空字段）；字段数超过 max 返回 -1。 */
static int nss_split(char *line, char **fields, int max)
{
    int n = 1;
    char *p;

    if (max < 1)
        return -1;
    fields[0] = line;
    for (p = line; *p != '\0'; p++)
    {
        if (*p == ':')
        {
            if (n >= max)
                return -1;
            *p = '\0';
            fields[n++] = p + 1;
        }
    }
    return n;
}

static int nss_parse_id(const char *s, uint32_t *out)
{
    uint64_t v = 0;

    if (s == NULL || *s == '\0')
        return -1;
    for (; *s != '\0'; s++)
    {
        if (*s < '0' || *s > '9')
            return -1;
        v = v * 10u + (uint64_t)(*s - '0');
        if (v > 0xFFFFFFFFULL)
            return -1;
    }
    *out = (uint32_t)v;
    return 0;
}

static int nss_fill_passwd(char **f, uid_t uid, gid_t gid,
                           struct passwd *pw, char *buf, size_t buflen)
{
    size_t l0 = strlen(f[0]) + 1;
    size_t l1 = strlen(f[1]) + 1;
    size_t l4 = strlen(f[4]) + 1;
    size_t l5 = strlen(f[5]) + 1;
    size_t l6 = strlen(f[6]) + 1;
    size_t need = l0 + l1 + l4 + l5 + l6;
    char *p;

    if (buf == NULL || need > buflen)
        return ERANGE;
    p = buf;
    pw->pw_name = p;
    memcpy(p, f[0], l0);
    p += l0;
    pw->pw_passwd = p;
    memcpy(p, f[1], l1);
    p += l1;
    pw->pw_uid = uid;
    pw->pw_gid = gid;
    pw->pw_gecos = p;
    memcpy(p, f[4], l4);
    p += l4;
    pw->pw_dir = p;
    memcpy(p, f[5], l5);
    p += l5;
    pw->pw_shell = p;
    memcpy(p, f[6], l6);
    return 0;
}

static int nss_find_passwd(int by_name, const char *name, uid_t uid,
                           struct passwd *pwd, char *buf, size_t buflen,
                           struct passwd **result)
{
    FILE *fp;
    char line[NSS_LINE_MAX];
    int rc = 0;

    if (result == NULL || pwd == NULL || (by_name && name == NULL))
        return EINVAL;
    *result = NULL;
    fp = fopen("/etc/passwd", "r");
    if (fp == NULL)
        return errno != 0 ? errno : ENOENT;
    while (fgets(line, (int)sizeof(line), fp) != NULL)
    {
        char *f[7];
        uint32_t u32, g32;
        uid_t u;
        gid_t g;
        int n;

        nss_strip_eol(line);
        if (line[0] == '\0' || line[0] == '#')
            continue;
        n = nss_split(line, f, 7);
        if (n != 7)
            continue;
        if (nss_parse_id(f[2], &u32) != 0 ||
            nss_parse_id(f[3], &g32) != 0)
            continue;
        u = (uid_t)u32;
        g = (gid_t)g32;
        if (by_name)
        {
            if (strcmp(f[0], name) != 0)
                continue;
        }
        else if (u != uid)
        {
            continue;
        }
        rc = nss_fill_passwd(f, u, g, pwd, buf, buflen);
        if (rc == 0)
            *result = pwd;
        break;
    }
    fclose(fp);
    return rc;
}

int getpwnam_r(const char *name, struct passwd *pwd, char *buf,
               size_t buflen, struct passwd **result)
{
    return nss_find_passwd(1, name, 0, pwd, buf, buflen, result);
}

int getpwuid_r(uid_t uid, struct passwd *pwd, char *buf, size_t buflen,
               struct passwd **result)
{
    return nss_find_passwd(0, NULL, uid, pwd, buf, buflen, result);
}

struct passwd *getpwnam(const char *name)
{
    static struct passwd pw;
    static char buf[NSS_STATIC_PW_BUF];
    struct passwd *res = NULL;
    int rc;

    errno = 0;
    rc = getpwnam_r(name, &pw, buf, sizeof(buf), &res);
    if (rc != 0)
    {
        errno = rc;
        return NULL;
    }
    if (res == NULL)
        errno = ENOENT;
    return res;
}

struct passwd *getpwent(void)
{
    return NULL;
}

void setpwent(void)
{
}

void endpwent(void)
{
}

struct passwd *getpwuid(uid_t uid)
{
    static struct passwd pw;
    static char buf[NSS_STATIC_PW_BUF];
    struct passwd *res = NULL;
    int rc;

    errno = 0;
    rc = getpwuid_r(uid, &pw, buf, sizeof(buf), &res);
    if (rc != 0)
    {
        errno = rc;
        return NULL;
    }
    if (res == NULL)
        errno = ENOENT;
    return res;
}

static int nss_split_members(char *list, char **out, int max)
{
    int n = 0;
    char *p = list;

    while (*p != '\0')
    {
        if (*p == ',')
        {
            p++;
            continue;
        }
        if (n >= max)
            return -1;
        out[n++] = p;
        while (*p != '\0' && *p != ',')
            p++;
        if (*p == ',')
        {
            *p = '\0';
            p++;
        }
    }
    return n;
}

static int nss_fill_group(char **f, char **members, int nmem, gid_t gid,
                          struct group *grp, char *buf, size_t buflen)
{
    size_t pad;
    size_t ptrbytes;
    size_t strbytes;
    size_t need;
    char *aligned;
    char **memarr;
    char *p;
    int i;

    if (buf == NULL)
        return ERANGE;
    pad = (sizeof(char *) - ((size_t)(uintptr_t)buf % sizeof(char *))) %
          sizeof(char *);
    ptrbytes = (size_t)(nmem + 1) * sizeof(char *);
    strbytes = strlen(f[0]) + 1 + strlen(f[1]) + 1;
    for (i = 0; i < nmem; i++)
        strbytes += strlen(members[i]) + 1;
    need = pad + ptrbytes + strbytes;
    if (need > buflen)
        return ERANGE;

    aligned = buf + pad;
    memarr = (char **)aligned;
    p = aligned + ptrbytes;
    grp->gr_name = p;
    memcpy(p, f[0], strlen(f[0]) + 1);
    p += strlen(f[0]) + 1;
    grp->gr_passwd = p;
    memcpy(p, f[1], strlen(f[1]) + 1);
    p += strlen(f[1]) + 1;
    grp->gr_gid = gid;
    for (i = 0; i < nmem; i++)
    {
        memarr[i] = p;
        memcpy(p, members[i], strlen(members[i]) + 1);
        p += strlen(members[i]) + 1;
    }
    memarr[nmem] = NULL;
    grp->gr_mem = memarr;
    return 0;
}

static int nss_find_group(int by_name, const char *name, gid_t gid,
                          struct group *grp, char *buf, size_t buflen,
                          struct group **result)
{
    FILE *fp;
    char line[NSS_LINE_MAX];
    int rc = 0;

    if (result == NULL || grp == NULL || (by_name && name == NULL))
        return EINVAL;
    *result = NULL;
    fp = fopen("/etc/group", "r");
    if (fp == NULL)
        return errno != 0 ? errno : ENOENT;
    while (fgets(line, (int)sizeof(line), fp) != NULL)
    {
        char *f[4];
        char *members[NSS_MAX_MEMBERS];
        uint32_t g32;
        gid_t g;
        int n;
        int nm;

        nss_strip_eol(line);
        if (line[0] == '\0' || line[0] == '#')
            continue;
        n = nss_split(line, f, 4);
        if (n != 4)
            continue;
        if (nss_parse_id(f[2], &g32) != 0)
            continue;
        g = (gid_t)g32;
        if (by_name)
        {
            if (strcmp(f[0], name) != 0)
                continue;
        }
        else if (g != gid)
        {
            continue;
        }
        nm = nss_split_members(f[3], members, NSS_MAX_MEMBERS);
        if (nm < 0)
            continue;
        rc = nss_fill_group(f, members, nm, g, grp, buf, buflen);
        if (rc == 0)
            *result = grp;
        break;
    }
    fclose(fp);
    return rc;
}

int getgrnam_r(const char *name, struct group *grp, char *buf,
               size_t buflen, struct group **result)
{
    return nss_find_group(1, name, 0, grp, buf, buflen, result);
}

int getgrgid_r(gid_t gid, struct group *grp, char *buf, size_t buflen,
               struct group **result)
{
    return nss_find_group(0, NULL, gid, grp, buf, buflen, result);
}

struct group *getgrnam(const char *name)
{
    static struct group grp;
    static char buf[NSS_STATIC_GR_BUF];
    struct group *res = NULL;
    int rc;

    errno = 0;
    rc = getgrnam_r(name, &grp, buf, sizeof(buf), &res);
    if (rc != 0)
    {
        errno = rc;
        return NULL;
    }
    if (res == NULL)
        errno = ENOENT;
    return res;
}

struct group *getgrgid(gid_t gid)
{
    static struct group grp;
    static char buf[NSS_STATIC_GR_BUF];
    struct group *res = NULL;
    int rc;

    errno = 0;
    rc = getgrgid_r(gid, &grp, buf, sizeof(buf), &res);
    if (rc != 0)
    {
        errno = rc;
        return NULL;
    }
    if (res == NULL)
        errno = ENOENT;
    return res;
}

static int nss_member_match(const char *list, const char *user)
{
    size_t ulen = strlen(user);
    const char *p = list;

    while (*p != '\0')
    {
        const char *start;
        size_t len;

        while (*p == ',')
            p++;
        if (*p == '\0')
            break;
        start = p;
        while (*p != '\0' && *p != ',')
            p++;
        len = (size_t)(p - start);
        if (len == ulen && memcmp(start, user, ulen) == 0)
            return 1;
    }
    return 0;
}

static int nss_gid_add(gid_t **arr, int *count, int *cap, gid_t g)
{
    int i;

    for (i = 0; i < *count; i++)
    {
        if ((*arr)[i] == g)
            return 0;
    }
    if (*count == *cap)
    {
        int ncap = *cap > 0 ? *cap * 2 : 16;
        gid_t *n = (gid_t *)realloc(*arr, (size_t)ncap * sizeof(gid_t));

        if (n == NULL)
            return -1;
        *arr = n;
        *cap = ncap;
    }
    (*arr)[(*count)++] = g;
    return 0;
}

int getgrouplist(const char *user, gid_t group, gid_t *groups, int *ngroups)
{
    FILE *fp;
    char line[NSS_LINE_MAX];
    gid_t *tmp = NULL;
    int count = 0;
    int cap = 0;
    int avail;
    int i;

    if (user == NULL || ngroups == NULL)
    {
        errno = EINVAL;
        return -1;
    }
    if (nss_gid_add(&tmp, &count, &cap, group) != 0)
    {
        errno = ENOMEM;
        return -1;
    }
    fp = fopen("/etc/group", "r");
    if (fp != NULL)
    {
        while (fgets(line, (int)sizeof(line), fp) != NULL)
        {
            char *f[4];
            uint32_t g32;
            int n;

            nss_strip_eol(line);
            if (line[0] == '\0' || line[0] == '#')
                continue;
            n = nss_split(line, f, 4);
            if (n != 4)
                continue;
            if (nss_parse_id(f[2], &g32) != 0)
                continue;
            if (!nss_member_match(f[3], user))
                continue;
            if (nss_gid_add(&tmp, &count, &cap, (gid_t)g32) != 0)
            {
                fclose(fp);
                free(tmp);
                errno = ENOMEM;
                return -1;
            }
        }
        fclose(fp);
    }

    avail = *ngroups;
    *ngroups = count;
    if (groups == NULL || avail < count)
    {
        free(tmp);
        if (avail < count)
            errno = ERANGE;
        return -1;
    }
    for (i = 0; i < count; i++)
        groups[i] = tmp[i];
    free(tmp);
    return count;
}

int initgroups(const char *user, gid_t group)
{
    gid_t groups[NGROUPS_MAX];
    int n = NGROUPS_MAX;
    int rc;

    errno = 0;
    rc = getgrouplist(user, group, groups, &n);
    if (rc < 0)
    {
        if (errno == 0)
            errno = ERANGE;
        return -1;
    }
    return setgroups((size_t)rc, groups);
}
