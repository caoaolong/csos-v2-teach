#include "app_icons.h"
#include "ico.h"
#include "comp.h"
#include <stdio.h>
#include <unistd.h>
#include <fcntl.h>
#include <errno.h>
#include <string.h>

#define APP_ICON_FILE_MAX 32768

typedef struct app_icon_map
{
    char app[APP_ICON_APP_MAX];
    char icon[APP_ICON_NAME_MAX];
} app_icon_map_t;

static char g_file_buf[APP_ICON_FILE_MAX];
static cs_app_icon_t g_icons[APP_ICON_MAX];
static int g_icon_count;
static app_icon_map_t g_map[APP_ICON_MAP_MAX];
static int g_map_count;
static char g_default[APP_ICON_NAME_MAX];
static int g_loaded;

static int name_eq(const char *a, const char *b)
{
    unsigned char ca;
    unsigned char cb;

    if (a == NULL || b == NULL)
        return 0;
    while (*a != '\0' && *b != '\0')
    {
        ca = (unsigned char)*a++;
        cb = (unsigned char)*b++;
        if (ca >= 'A' && ca <= 'Z')
            ca = (unsigned char)(ca - 'A' + 'a');
        if (cb >= 'A' && cb <= 'Z')
            cb = (unsigned char)(cb - 'A' + 'a');
        if (ca != cb)
            return 0;
    }
    return *a == '\0' && *b == '\0';
}

static void copy_name(char *dst, unsigned long cap, const char *src)
{
    unsigned long i = 0;

    if (dst == NULL || cap == 0)
        return;
    if (src != NULL)
    {
        while (src[i] != '\0' && i + 1 < cap)
        {
            dst[i] = src[i];
            i++;
        }
    }
    dst[i] = '\0';
}

static int next_token(char **pp, char *out, unsigned long cap)
{
    char *p = *pp;
    unsigned long n = 0;

    while (*p == ' ' || *p == '\t')
        p++;
    if (*p == '\0')
        return 0;
    while (*p != '\0' && *p != ' ' && *p != '\t')
    {
        if (out != NULL && n + 1 < cap)
            out[n] = *p;
        n++;
        p++;
    }
    if (out != NULL && cap > 0)
        out[n < cap ? n : cap - 1] = '\0';
    *pp = p;
    return 1;
}

static int parse_dec(const char *s, uint32_t *out)
{
    uint32_t v = 0;

    if (s == NULL || *s == '\0')
        return -1;
    while (*s != '\0')
    {
        if (*s < '0' || *s > '9')
            return -1;
        v = v * 10u + (uint32_t)(*s - '0');
        s++;
    }
    if (out != NULL)
        *out = v;
    return 0;
}

static int parse_hex32(const char *s, uint32_t *out)
{
    uint32_t v = 0;
    int digits = 0;

    if (s == NULL)
        return -1;
    if (s[0] == '0' && (s[1] == 'x' || s[1] == 'X'))
        s += 2;
    else if (s[0] == '#')
        s++;
    while (*s != '\0')
    {
        char c = *s++;
        uint32_t d;

        if (c >= '0' && c <= '9')
            d = (uint32_t)(c - '0');
        else if (c >= 'a' && c <= 'f')
            d = (uint32_t)(c - 'a' + 10);
        else if (c >= 'A' && c <= 'F')
            d = (uint32_t)(c - 'A' + 10);
        else
            return -1;
        v = (v << 4) | d;
        digits++;
    }
    if (digits == 0)
        return -1;
    if (out != NULL)
        *out = v;
    return 0;
}

static const cs_app_icon_t *find_icon(const char *name)
{
    int i;

    if (name == NULL)
        return NULL;
    for (i = 0; i < g_icon_count; i++)
    {
        if (name_eq(g_icons[i].name, name))
            return &g_icons[i];
    }
    return NULL;
}

static int ensure_icon_ref(const char *ref)
{
    if (ref == NULL || ref[0] == '\0')
        return -1;
    if (find_icon(ref) != NULL)
        return 0;
    if (g_icon_count >= APP_ICON_MAX)
        return -1;
    if (ico_load_file(ref, g_icons[g_icon_count].pixels,
                      APP_ICON_GLYPH_W, APP_ICON_GLYPH_H) != 0)
    {
        log_failure("ICON", "load ico %s failed\n", ref);
        return -1;
    }
    copy_name(g_icons[g_icon_count].name, sizeof(g_icons[g_icon_count].name),
              ref);
    log_success("ICON", "loaded ico %s\n", ref);
    g_icon_count++;
    return 0;
}

static int strip_line(char *s)
{
    unsigned long n = 0;
    char *p = s;

    while (*p == ' ' || *p == '\t')
        p++;
    while (p[n] != '\0' && p[n] != '\r' && p[n] != '\n')
        n++;
    if (p != s)
    {
        unsigned long i;
        for (i = 0; i < n; i++)
            s[i] = p[i];
    }
    s[n] = '\0';
    while (n > 0 && (s[n - 1] == ' ' || s[n - 1] == '\t'))
        s[--n] = '\0';
    return 0;
}

int app_icons_load(const char *path)
{
    int fd;
    long total = 0;
    uint32_t palette[128];
    uint32_t glyph_w = 0;
    uint32_t glyph_h = 0;
    char *p;
    int i;

    g_icon_count = 0;
    g_map_count = 0;
    g_default[0] = '\0';
    g_loaded = 0;
    for (i = 0; i < 128; i++)
        palette[i] = 0;
    if (path == NULL)
        return -1;
    fd = open(path, O_RDONLY);
    if (fd < 0)
    {
        log_failure("ICON", "open %s failed errno=%d\n", path, errno);
        return -1;
    }
    while (total < (long)(sizeof(g_file_buf) - 1))
    {
        long n = read(fd, g_file_buf + total,
                      (unsigned long)(sizeof(g_file_buf) - 1 - (unsigned long)total));

        if (n < 0)
        {
            if (errno == EINTR)
                continue;
            close(fd);
            log_failure("ICON", "read %s failed errno=%d\n", path, errno);
            return -1;
        }
        if (n == 0)
            break;
        total += n;
    }
    close(fd);
    g_file_buf[total] = '\0';
    p = g_file_buf;
    while (*p != '\0')
    {
        char *line = p;
        char cmd[32];
        char a[64];
        char b[64];
        char *q;

        while (*p != '\0' && *p != '\n')
            p++;
        if (*p == '\n')
            *p++ = '\0';
        strip_line(line);
        if (line[0] == '\0' || line[0] == '#')
            continue;
        q = line;
        if (!next_token(&q, cmd, sizeof(cmd)))
            continue;
        if (strcmp(cmd, "GLYPH") == 0)
        {
            if (!next_token(&q, a, sizeof(a)) ||
                !next_token(&q, b, sizeof(b)) ||
                parse_dec(a, &glyph_w) != 0 || parse_dec(b, &glyph_h) != 0 ||
                glyph_w != APP_ICON_GLYPH_W || glyph_h != APP_ICON_GLYPH_H)
            {
                log_failure("ICON", "bad GLYPH in %s\n", path);
                return -1;
            }
        }
        else if (strcmp(cmd, "PALETTE") == 0)
        {
            uint32_t color;

            if (!next_token(&q, a, sizeof(a)) || a[0] == '\0' ||
                a[1] != '\0' || !next_token(&q, b, sizeof(b)) ||
                parse_hex32(b, &color) != 0)
            {
                log_failure("ICON", "bad PALETTE in %s\n", path);
                return -1;
            }
            palette[(unsigned char)a[0]] = color;
        }
        else if (strcmp(cmd, "DEFAULT") == 0)
        {
            if (!next_token(&q, a, sizeof(a)) || a[0] == '\0')
            {
                log_failure("ICON", "bad DEFAULT in %s\n", path);
                return -1;
            }
            copy_name(g_default, sizeof(g_default), a);
        }
        else if (strcmp(cmd, "APP") == 0)
        {
            if (!next_token(&q, a, sizeof(a)) || !next_token(&q, b, sizeof(b)) ||
                a[0] == '\0' || b[0] == '\0')
            {
                log_failure("ICON", "bad APP in %s\n", path);
                return -1;
            }
            if (g_map_count >= APP_ICON_MAP_MAX)
                continue;
            copy_name(g_map[g_map_count].app, sizeof(g_map[g_map_count].app),
                      a);
            copy_name(g_map[g_map_count].icon, sizeof(g_map[g_map_count].icon),
                      b);
            g_map_count++;
        }
        else if (strcmp(cmd, "ICON") == 0)
        {
            int row;
            uint32_t height;
            uint32_t width;
            cs_app_icon_t *ic;

            if (!next_token(&q, a, sizeof(a)) || a[0] == '\0' || g_icon_count >= APP_ICON_MAX ||
                glyph_w == 0 || glyph_h == 0)
            {
                log_failure("ICON", "bad ICON in %s\n", path);
                return -1;
            }
            height = glyph_h;
            width = glyph_w;
            ic = &g_icons[g_icon_count++];
            copy_name(ic->name, sizeof(ic->name), a);
            for (row = 0; row < (int)height; row++)
            {
                char *rowp;
                uint32_t col;

                if (*p == '\0')
                {
                    log_failure("ICON", "truncated ICON %s\n", a);
                    return -1;
                }
                rowp = p;
                while (*p != '\0' && *p != '\n')
                    p++;
                if (*p == '\n')
                    *p++ = '\0';
                strip_line(rowp);
                for (col = 0; col < width; col++)
                {
                    unsigned char ch = (unsigned char)rowp[col];
                    uint32_t color = 0;

                    if (ch != '\0' && ch < 128)
                        color = palette[ch];
                    if (ch == '.' || color == 0)
                        color = 0;
                    else if ((color & 0xFF000000u) == 0)
                        color |= 0xFF000000u;
                    ic->pixels[(uint32_t)row * APP_ICON_GLYPH_W + col] = color;
                }
            }
            /* 可选 ENDICON 行：后续主循环会作为未知命令安全跳过 */
        }
        /* 其他行（含 ENDICON/注释）忽略 */
    }
    if (glyph_w != APP_ICON_GLYPH_W || glyph_h != APP_ICON_GLYPH_H)
    {
        log_failure("ICON", "missing/invalid GLYPH in %s\n", path);
        return -1;
    }
    if (g_default[0] == '\0' && g_icon_count > 0)
        copy_name(g_default, sizeof(g_default), g_icons[0].name);
    if (g_default[0] == '\0')
    {
        log_failure("ICON", "missing DEFAULT in %s\n", path);
        return -1;
    }
    (void)ensure_icon_ref(g_default);
    for (i = 0; i < g_map_count; i++)
        (void)ensure_icon_ref(g_map[i].icon);
    if (g_icon_count <= 0)
    {
        log_failure("ICON", "no valid icon loaded from %s\n", path);
        return -1;
    }
    g_loaded = 1;
    log_success("ICON", "loaded %d icon(s), %d mapping(s), default=%s\n",
                g_icon_count, g_map_count, g_default);
    return 0;
}

const cs_app_icon_t *app_icons_lookup(const char *app)
{
    int i;

    if (!g_loaded)
        return NULL;
    for (i = 0; i < g_map_count; i++)
    {
        if (name_eq(g_map[i].app, app))
        {
            const cs_app_icon_t *ic = find_icon(g_map[i].icon);

            if (ic != NULL)
                return ic;
        }
    }
    {
        const cs_app_icon_t *ic = find_icon(g_default);

        if (ic != NULL)
            return ic;
    }
    return &g_icons[0];
}
