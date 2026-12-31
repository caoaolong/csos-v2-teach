#include <userdb.h>
#include <crypto.h>
#include <errno.h>
#include <fcntl.h>
#include <grp.h>
#include <pwd.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#define USERDB_PASSWD_PATH "/etc/passwd"
#define USERDB_SHADOW_PATH "/etc/shadow"
#define USERDB_GROUP_PATH  "/etc/group"
#define USERDB_SHADOW_FIELDS 9
#define USERDB_HASH_ITER 4096

static char *read_file_all(const char *path, size_t *len_out)
{
    int fd = open(path, O_RDONLY);
    size_t cap = 4096;
    size_t len = 0;
    char *buf;

    if (fd < 0)
        return NULL;
    buf = (char *)malloc(cap + 1);
    if (buf == NULL)
    {
        close(fd);
        return NULL;
    }
    for (;;)
    {
        ssize_t n;

        if (len == cap)
        {
            char *nb = (char *)realloc(buf, cap * 2 + 1);

            if (nb == NULL)
            {
                free(buf);
                close(fd);
                return NULL;
            }
            buf = nb;
            cap *= 2;
        }
        n = read(fd, buf + len, cap - len);
        if (n < 0)
        {
            if (errno == EINTR)
                continue;
            free(buf);
            close(fd);
            return NULL;
        }
        if (n == 0)
            break;
        len += (size_t)n;
    }
    close(fd);
    buf[len] = '\0';
    if (len_out != NULL)
        *len_out = len;
    return buf;
}

static int write_file_all(const char *path, const char *buf, size_t len,
                          mode_t mode)
{
    char tmp[128];
    int fd;
    size_t done = 0;
    int rc = 0;

    if (strlen(path) + 5 >= sizeof(tmp))
    {
        errno = ENAMETOOLONG;
        return -1;
    }
    snprintf(tmp, sizeof(tmp), "%s.tmp", path);
    fd = open(tmp, O_WRONLY | O_CREAT | O_TRUNC, mode);
    if (fd < 0)
        return -1;
    while (done < len)
    {
        ssize_t n = write(fd, buf + done, len - done);

        if (n < 0)
        {
            if (errno == EINTR)
                continue;
            rc = -1;
            break;
        }
        if (n == 0)
        {
            rc = -1;
            break;
        }
        done += (size_t)n;
    }
    (void)fsync(fd);
    close(fd);
    if (rc == 0)
    {
        (void)chown(tmp, 0, 0);
        (void)chmod(tmp, mode);
        if (rename(tmp, path) != 0)
            rc = -1;
    }
    if (rc != 0)
        (void)unlink(tmp);
    return rc;
}

static int split_colon(char *line, char **fields, int max)
{
    int n = 1;
    char *p = line;

    if (max < 1)
        return -1;
    fields[0] = line;
    while (*p != '\0')
    {
        if (*p == ':')
        {
            if (n >= max)
                return -1;
            *p = '\0';
            fields[n++] = p + 1;
        }
        p++;
    }
    return n;
}

static int line_has_name(const char *line, const char *name)
{
    size_t n = strlen(name);

    return strncmp(line, name, n) == 0 && line[n] == ':';
}

/* 修改 passwd/shadow/group 中指定行的某个字段（不改变文件其余内容）。 */
static int db_field_file(const char *path, const char *name, int field,
                         const char *value, mode_t mode)
{
    size_t len = 0;
    char *src = read_file_all(path, &len);
    char *out;
    size_t cap, olen = 0;
    char *p;
    int replaced = 0;
    int rc = -1;

    if (src == NULL)
        return -1;
    cap = len + strlen(value) + 64;
    out = (char *)malloc(cap);
    if (out == NULL)
    {
        free(src);
        return -1;
    }
    p = src;
    while (*p != '\0')
    {
        char *nl = strchr(p, '\n');
        size_t llen = nl != NULL ? (size_t)(nl - p) : strlen(p);
        char line[512];

        if (llen >= sizeof(line))
            llen = sizeof(line) - 1;
        memcpy(line, p, llen);
        line[llen] = '\0';
        if (line_has_name(line, name))
        {
            char *f[16];
            int nf = split_colon(line, f, 16);
            size_t need = 0;
            int i;

            if (nf <= field || field < 0)
                goto copy_orig;
            for (i = 0; i < nf; i++)
                need += (i == field ? strlen(value) : strlen(f[i])) + 1;
            if (olen + need + 2 > cap)
                goto fail;
            for (i = 0; i < nf; i++)
            {
                const char *s = (i == field) ? value : f[i];
                size_t sl = strlen(s);

                memcpy(out + olen, s, sl);
                olen += sl;
                if (i + 1 < nf)
                    out[olen++] = ':';
            }
            out[olen++] = '\n';
            replaced = 1;
            p = nl != NULL ? nl + 1 : p + strlen(p);
            continue;
        }
copy_orig:
        if (olen + (nl != NULL ? llen + 1 : llen) + 2 > cap)
            goto fail;
        memcpy(out + olen, p, nl != NULL ? llen + 1 : llen);
        olen += nl != NULL ? llen + 1 : llen;
        p = nl != NULL ? nl + 1 : p + strlen(p);
    }
    if (replaced)
        rc = write_file_all(path, out, olen, mode);
    else
        errno = ENOENT;
fail:
    free(out);
    free(src);
    return rc;
}

int userdb_passwd_field(const char *user, int field, const char *value)
{
    return db_field_file(USERDB_PASSWD_PATH, user, field, value, 0644);
}

int userdb_group_field(const char *group, int field, const char *value)
{
    return db_field_file(USERDB_GROUP_PATH, group, field, value, 0644);
}

static int userdb_shadow_field(const char *user, int field, const char *value)
{
    return db_field_file(USERDB_SHADOW_PATH, user, field, value, 0600);
}

static int append_line(const char *path, const char *line, mode_t mode)
{
    size_t len = 0;
    char *src = read_file_all(path, &len);
    size_t llen = strlen(line);
    int need_nl = (len > 0 && src[len - 1] != '\n');
    char *out = (char *)malloc(len + llen + (need_nl ? 3 : 2));
    int rc;

    if (src == NULL || out == NULL)
    {
        free(src);
        free(out);
        return -1;
    }
    memcpy(out, src, len);
    if (need_nl)
        out[len++] = '\n';
    memcpy(out + len, line, llen);
    len += llen;
    if (llen == 0 || line[llen - 1] != '\n')
        out[len++] = '\n';
    rc = write_file_all(path, out, len, mode);
    free(out);
    free(src);
    return rc;
}

static int remove_lines_by_name(const char *path, const char *name, mode_t mode)
{
    size_t len = 0;
    char *src = read_file_all(path, &len);
    char *out;
    char *p;
    size_t olen = 0;
    int removed = 0;

    if (src == NULL)
        return -1;
    out = (char *)malloc(len + 1);
    if (out == NULL)
    {
        free(src);
        return -1;
    }
    p = src;
    while (*p != '\0')
    {
        char *nl = strchr(p, '\n');
        size_t llen = nl != NULL ? (size_t)(nl - p) : strlen(p);
        char line[512];

        if (llen >= sizeof(line))
            llen = sizeof(line) - 1;
        memcpy(line, p, llen);
        line[llen] = '\0';
        if (line_has_name(line, name))
        {
            removed++;
        }
        else
        {
            memcpy(out + olen, p, nl != NULL ? llen + 1 : llen);
            olen += nl != NULL ? llen + 1 : llen;
        }
        p = nl != NULL ? nl + 1 : p + strlen(p);
    }
    if (removed > 0 && write_file_all(path, out, olen, mode) != 0)
        removed = -1;
    free(out);
    free(src);
    return removed;
}

static void hex_encode(const uint8_t *in, size_t len, char *out)
{
    static const char h[] = "0123456789abcdef";
    size_t i;

    for (i = 0; i < len; i++)
    {
        out[i * 2] = h[in[i] >> 4];
        out[i * 2 + 1] = h[in[i] & 15];
    }
    out[len * 2] = '\0';
}

static int hex_val(char c)
{
    if (c >= '0' && c <= '9')
        return c - '0';
    if (c >= 'a' && c <= 'f')
        return c - 'a' + 10;
    if (c >= 'A' && c <= 'F')
        return c - 'A' + 10;
    return -1;
}

static int hex_decode(const char *in, uint8_t *out, size_t out_len)
{
    size_t i;

    for (i = 0; i < out_len; i++)
    {
        int hi = hex_val(in[i * 2]);
        int lo = hex_val(in[i * 2 + 1]);

        if (hi < 0 || lo < 0)
            return -1;
        out[i] = (uint8_t)((hi << 4) | lo);
    }
    return 0;
}

static void hash_iterate(const char *password, const uint8_t *salt,
                         int iters, uint8_t digest[32])
{
    cs_sha256_ctx_t ctx;
    int i;

    cs_sha256_init(&ctx);
    cs_sha256_update(&ctx, password, strlen(password));
    cs_sha256_update(&ctx, salt, 16);
    cs_sha256_final(&ctx, digest);
    for (i = 1; i < iters; i++)
    {
        cs_sha256_init(&ctx);
        cs_sha256_update(&ctx, digest, 32);
        cs_sha256_update(&ctx, salt, 16);
        cs_sha256_final(&ctx, digest);
    }
}

int userdb_hash_password(const char *password, char *out, size_t cap)
{
    uint8_t salt[16];
    uint8_t digest[32];
    char salt_hex[33];
    char digest_hex[65];
    int n;

    if (password == NULL || out == NULL)
    {
        errno = EINVAL;
        return -1;
    }
    (void)cs_random_bytes(salt, sizeof(salt));
    hash_iterate(password, salt, USERDB_HASH_ITER, digest);
    hex_encode(salt, sizeof(salt), salt_hex);
    hex_encode(digest, sizeof(digest), digest_hex);
    n = snprintf(out, cap, "$csos$%d$%s$%s", USERDB_HASH_ITER,
                 salt_hex, digest_hex);
    if (n <= 0 || (size_t)n >= cap)
    {
        errno = ERANGE;
        return -1;
    }
    return 0;
}

int userdb_verify_password(const char *password, const char *hash)
{
    int iters = 0;
    const char *p;
    const char *salt_s;
    const char *digest_s;
    uint8_t salt[16];
    uint8_t digest[32];
    char calc[65];

    if (password == NULL || hash == NULL)
        return -1;
    if (strncmp(hash, "$csos$", 6) != 0)
        return -1;
    p = hash + 6;
    while (*p >= '0' && *p <= '9')
    {
        iters = iters * 10 + (*p - '0');
        if (iters > 1000000)
            return -1;
        p++;
    }
    if (iters < 1 || *p != '$')
        return -1;
    p++;
    salt_s = p;
    p = strchr(salt_s, '$');
    if (p == NULL || p - salt_s != 32)
        return -1;
    digest_s = p + 1;
    if (strlen(digest_s) != 64)
        return -1;
    if (hex_decode(salt_s, salt, 16) != 0 ||
        hex_decode(digest_s, digest, 32) != 0)
        return -1;
    hash_iterate(password, salt, iters, digest);
    hex_encode(digest, 32, calc);
    if (strcmp(calc, digest_s) != 0)
        return 1;
    return 0;
}

int userdb_get_password_hash(const char *user, char *out, size_t cap)
{
    size_t len = 0;
    char *src = read_file_all(USERDB_SHADOW_PATH, &len);
    char *p;

    if (src == NULL)
        return -1;
    p = src;
    while (*p != '\0')
    {
        char *nl = strchr(p, '\n');
        size_t llen = nl != NULL ? (size_t)(nl - p) : strlen(p);
        char line[512];

        if (llen >= sizeof(line))
            llen = sizeof(line) - 1;
        memcpy(line, p, llen);
        line[llen] = '\0';
        if (line_has_name(line, user))
        {
            char *f[16];
            int nf = split_colon(line, f, 16);

            if (nf >= 2 && strlen(f[1]) < cap)
            {
                memcpy(out, f[1], strlen(f[1]) + 1);
                free(src);
                return 0;
            }
        }
        p = nl != NULL ? nl + 1 : p + strlen(p);
    }
    free(src);
    errno = ENOENT;
    return -1;
}

int userdb_check_login(const char *user, const char *password)
{
    char hash[256];

    if (userdb_get_password_hash(user, hash, sizeof(hash)) != 0)
        return -1;
    if (hash[0] == '!' || hash[0] == '*' || hash[0] == '\0')
        return -1;
    if (userdb_verify_password(password, hash) != 0)
        return -1;
    return 0;
}

int userdb_set_password(const char *user, const char *hash)
{
    char line[512];

    if (user == NULL || hash == NULL)
    {
        errno = EINVAL;
        return -1;
    }
    if (userdb_shadow_field(user, 1, hash) == 0)
        return 0;
    if (errno != ENOENT)
        return -1;
    if (getpwnam(user) == NULL)
    {
        errno = ENOENT;
        return -1;
    }
    snprintf(line, sizeof(line), "%s:%s:0:0:99999:7:::", user, hash);
    return append_line(USERDB_SHADOW_PATH, line, 0600);
}

int userdb_add_user(const char *name, uid_t uid, gid_t gid,
                    const char *gecos, const char *home, const char *shell,
                    const char *hash)
{
    char line[512];

    if (name == NULL || name[0] == '\0' || strchr(name, ':') != NULL)
    {
        errno = EINVAL;
        return -1;
    }
    if (getpwnam(name) != NULL)
    {
        errno = EEXIST;
        return -1;
    }
    snprintf(line, sizeof(line), "%s:x:%u:%u:%s:%s:%s", name,
             (unsigned)uid, (unsigned)gid, gecos ? gecos : "",
             home ? home : "/", shell ? shell : "/bin/sh");
    if (append_line(USERDB_PASSWD_PATH, line, 0644) != 0)
        return -1;
    snprintf(line, sizeof(line), "%s:%s:0:0:99999:7:::", name,
             hash != NULL ? hash : "!");
    if (append_line(USERDB_SHADOW_PATH, line, 0600) != 0)
    {
        (void)remove_lines_by_name(USERDB_PASSWD_PATH, name, 0644);
        return -1;
    }
    return 0;
}

int userdb_del_user(const char *name)
{
    int rc1, rc2;

    rc1 = remove_lines_by_name(USERDB_PASSWD_PATH, name, 0644);
    rc2 = remove_lines_by_name(USERDB_SHADOW_PATH, name, 0600);
    if (rc1 <= 0)
    {
        errno = ENOENT;
        return -1;
    }
    (void)rc2;
    return 0;
}

int userdb_add_group(const char *name, gid_t gid, const char *members)
{
    char line[512];

    if (name == NULL || name[0] == '\0' || strchr(name, ':') != NULL)
    {
        errno = EINVAL;
        return -1;
    }
    if (getgrnam(name) != NULL)
    {
        errno = EEXIST;
        return -1;
    }
    snprintf(line, sizeof(line), "%s:x:%u:%s", name, (unsigned)gid,
             members != NULL ? members : "");
    return append_line(USERDB_GROUP_PATH, line, 0644);
}

int userdb_del_group(const char *name)
{
    int rc = remove_lines_by_name(USERDB_GROUP_PATH, name, 0644);

    if (rc <= 0)
    {
        errno = ENOENT;
        return -1;
    }
    return 0;
}

int userdb_add_user_to_group(const char *user, const char *group)
{
    struct group *gr = getgrnam(group);
    char members[1024];
    int i;

    if (gr == NULL)
    {
        errno = ENOENT;
        return -1;
    }
    members[0] = '\0';
    for (i = 0; gr->gr_mem[i] != NULL; i++)
    {
        if (strcmp(gr->gr_mem[i], user) == 0)
            return 0;
        if (members[0] != '\0' &&
            strlen(members) + 1 < sizeof(members))
            strcat(members, ",");
        if (strlen(members) + strlen(gr->gr_mem[i]) + 1 >= sizeof(members))
            return -1;
        strcat(members, gr->gr_mem[i]);
    }
    if (members[0] != '\0' && strlen(members) + 1 < sizeof(members))
        strcat(members, ",");
    if (strlen(members) + strlen(user) + 1 >= sizeof(members))
        return -1;
    strcat(members, user);
    return userdb_group_field(group, 3, members);
}

static int remove_member_from_group(const char *group, const char *user)
{
    struct group *gr = getgrnam(group);
    char members[1024];
    char *p;
    int wrote = 0;

    if (gr == NULL)
        return 0;
    members[0] = '\0';
    for (p = gr->gr_mem[0]; p != NULL && *p != '\0';)
    {
        char *comma = strchr(p, ',');
        size_t n = comma != NULL ? (size_t)(comma - p) : strlen(p);

        if (!(n == strlen(user) && strncmp(p, user, n) == 0))
        {
            if (wrote && strlen(members) + 1 < sizeof(members))
                strcat(members, ",");
            if (strlen(members) + n + 1 >= sizeof(members))
                return -1;
            strncat(members, p, n);
            wrote = 1;
        }
        if (comma == NULL)
            break;
        p = comma + 1;
    }
    if (strcmp(members, "") == 0 && gr->gr_mem[0] == NULL)
        return 0;
    return userdb_group_field(group, 3, members);
}

int userdb_remove_user_from_groups(const char *user)
{
    size_t len = 0;
    char *src = read_file_all(USERDB_GROUP_PATH, &len);
    char *p;
    char groups[64][64];
    int ng = 0;
    int i;

    if (src == NULL)
        return -1;
    p = src;
    while (*p != '\0' && ng < 64)
    {
        char *nl = strchr(p, '\n');
        size_t llen = nl != NULL ? (size_t)(nl - p) : strlen(p);
        char line[512];

        if (llen >= sizeof(line))
            llen = sizeof(line) - 1;
        memcpy(line, p, llen);
        line[llen] = '\0';
        if (line[0] != '\0' && line[0] != '#')
        {
            char *colon = strchr(line, ':');

            if (colon != NULL)
            {
                *colon = '\0';
                if (strlen(line) < sizeof(groups[0]))
                    strcpy(groups[ng++], line);
            }
        }
        p = nl != NULL ? nl + 1 : p + strlen(p);
    }
    free(src);
    for (i = 0; i < ng; i++)
        (void)remove_member_from_group(groups[i], user);
    return 0;
}

static int rename_member_in_group(const char *group, const char *old_name,
                                  const char *new_name)
{
    struct group *gr = getgrnam(group);
    char members[1024];
    int i;
    int changed = 0;

    if (gr == NULL)
        return 0;
    members[0] = '\0';
    for (i = 0; gr->gr_mem[i] != NULL; i++)
    {
        const char *m = gr->gr_mem[i];

        if (strcmp(m, old_name) == 0)
        {
            m = new_name;
            changed = 1;
        }
        if (members[0] != '\0' && strlen(members) + 1 < sizeof(members))
            strcat(members, ",");
        if (strlen(members) + strlen(m) + 1 >= sizeof(members))
            return -1;
        strcat(members, m);
    }
    if (!changed)
        return 0;
    return userdb_group_field(group, 3, members);
}

static int rename_user_in_groups(const char *old_name, const char *new_name)
{
    size_t len = 0;
    char *src = read_file_all(USERDB_GROUP_PATH, &len);
    char *p;
    char groups[64][64];
    int ng = 0;
    int i;

    if (src == NULL)
        return -1;
    p = src;
    while (*p != '\0' && ng < 64)
    {
        char *nl = strchr(p, '\n');
        size_t llen = nl != NULL ? (size_t)(nl - p) : strlen(p);
        char line[512];

        if (llen >= sizeof(line))
            llen = sizeof(line) - 1;
        memcpy(line, p, llen);
        line[llen] = '\0';
        if (line[0] != '\0' && line[0] != '#')
        {
            char *colon = strchr(line, ':');

            if (colon != NULL)
            {
                *colon = '\0';
                if (strlen(line) < sizeof(groups[0]))
                    strcpy(groups[ng++], line);
            }
        }
        p = nl != NULL ? nl + 1 : p + strlen(p);
    }
    free(src);
    for (i = 0; i < ng; i++)
        (void)rename_member_in_group(groups[i], old_name, new_name);
    return 0;
}

int userdb_set_user_groups(const char *user, const char *groups_csv)
{
    char copy[512];
    char *p;

    if (userdb_remove_user_from_groups(user) != 0)
        return -1;
    if (groups_csv == NULL || groups_csv[0] == '\0')
        return 0;
    strncpy(copy, groups_csv, sizeof(copy) - 1);
    copy[sizeof(copy) - 1] = '\0';
    p = copy;
    while (*p != '\0')
    {
        char *comma = strchr(p, ',');

        if (comma != NULL)
            *comma = '\0';
        if (*p != '\0' && userdb_add_user_to_group(user, p) != 0)
            return -1;
        if (comma == NULL)
            break;
        p = comma + 1;
    }
    return 0;
}

uid_t userdb_next_uid(void)
{
    uid_t u;

    for (u = 1000; u < 60000; u++)
    {
        if (getpwuid(u) == NULL)
            return u;
    }
    return 1000;
}

gid_t userdb_next_gid(void)
{
    gid_t g;

    for (g = 1000; g < 60000; g++)
    {
        if (getgrgid(g) == NULL)
            return g;
    }
    return 1000;
}

int userdb_passwd_rename(const char *old_name, const char *new_name)
{
    size_t len = 0;
    char *src = read_file_all(USERDB_PASSWD_PATH, &len);
    char *out;
    char *p;
    size_t olen = 0;
    int found = 0;

    if (src == NULL)
        return -1;
    out = (char *)malloc(len + strlen(new_name) + 32);
    if (out == NULL)
    {
        free(src);
        return -1;
    }
    p = src;
    while (*p != '\0')
    {
        char *nl = strchr(p, '\n');
        size_t llen = nl != NULL ? (size_t)(nl - p) : strlen(p);
        char line[512];

        if (llen >= sizeof(line))
            llen = sizeof(line) - 1;
        memcpy(line, p, llen);
        line[llen] = '\0';
        if (line_has_name(line, old_name))
        {
            size_t old_len = strlen(old_name);
            size_t line_total = nl != NULL ? llen + 1 : llen;
            size_t tail_len = line_total - old_len;
            size_t new_len = strlen(new_name);
            size_t need = new_len + tail_len;

            if (olen + need + 2 > len + strlen(new_name) + 32)
            {
                free(out);
                free(src);
                return -1;
            }
            memcpy(out + olen, new_name, new_len);
            olen += new_len;
            memcpy(out + olen, p + old_len, tail_len);
            olen += tail_len;
            found = 1;
        }
        else
        {
            memcpy(out + olen, p, nl != NULL ? llen + 1 : llen);
            olen += nl != NULL ? llen + 1 : llen;
        }
        p = nl != NULL ? nl + 1 : p + strlen(p);
    }
    free(src);
    if (!found)
    {
        free(out);
        errno = ENOENT;
        return -1;
    }
    if (write_file_all(USERDB_PASSWD_PATH, out, olen, 0644) != 0)
    {
        free(out);
        return -1;
    }
    free(out);
    /* shadow 与 group 成员同步改名 */
    {
        size_t slen = 0;
        char *ssrc = read_file_all(USERDB_SHADOW_PATH, &slen);

        if (ssrc != NULL)
        {
            char *sout = (char *)malloc(slen + strlen(new_name) + 32);
            size_t so = 0;
            char *sp = ssrc;

            if (sout != NULL)
            {
                while (*sp != '\0')
                {
                    char *nl = strchr(sp, '\n');
                    size_t llen = nl != NULL ? (size_t)(nl - sp) : strlen(sp);
                    char line[512];

                    if (llen >= sizeof(line))
                        llen = sizeof(line) - 1;
                    memcpy(line, sp, llen);
                    line[llen] = '\0';
                    if (line_has_name(line, old_name))
                    {
                        size_t old_len = strlen(old_name);
                        size_t line_total = nl != NULL ? llen + 1 : llen;
                        size_t tail_len = line_total - old_len;

                        memcpy(sout + so, new_name, strlen(new_name));
                        so += strlen(new_name);
                        memcpy(sout + so, sp + old_len, tail_len);
                        so += tail_len;
                    }
                    else
                    {
                        memcpy(sout + so, sp, nl != NULL ? llen + 1 : llen);
                        so += nl != NULL ? llen + 1 : llen;
                    }
                    sp = nl != NULL ? nl + 1 : sp + strlen(sp);
                }
                (void)write_file_all(USERDB_SHADOW_PATH, sout, so, 0600);
                free(sout);
            }
            free(ssrc);
        }
    }
    (void)rename_user_in_groups(old_name, new_name);
    return 0;
}
