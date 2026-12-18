#include "desktop_cfg.h"
#include <unistd.h>
#include <fcntl.h>
#include <errno.h>
#include <string.h>

#define DESKTOP_CFG_MAX_BYTES 4096u

static int cfg_is_space(char c)
{
    return c == ' ' || c == '\t' || c == '\r' || c == '\n';
}

static const char *skip_space(const char *p, const char *end)
{
    while (p < end && cfg_is_space(*p))
        p++;
    return p;
}

static const char *trim_end(const char *s, const char *end)
{
    while (end > s && cfg_is_space(end[-1]))
        end--;
    return end;
}

static int key_equals(const char *s, const char *end, const char *name)
{
    unsigned long n = 0;

    while (name[n] != '\0')
        n++;
    return (unsigned long)(end - s) == n && memcmp(s, name, n) == 0;
}

static int parse_background(const char *value, const char *end,
                            desktop_cfg_t *cfg)
{
    char quote;
    const char *path_start;
    const char *path_end;
    const char *p;
    const char *mode_start;
    const char *mode_end;
    unsigned long len;

    p = skip_space(value, end);
    if (p >= end || (*p != '"' && *p != '\''))
        return -1;
    quote = *p++;
    path_start = p;
    while (p < end && *p != quote)
        p++;
    if (p >= end)
        return -1;
    path_end = p++;
    len = (unsigned long)(path_end - path_start);
    if (len == 0 || len >= sizeof(cfg->background))
        return -1;
    memcpy(cfg->background, path_start, len);
    cfg->background[len] = '\0';

    p = skip_space(p, end);
    if (p >= end || *p != ',')
        return -1;
    p = skip_space(p + 1, end);
    mode_start = p;
    while (p < end && !cfg_is_space(*p) && *p != '#')
        p++;
    mode_end = trim_end(mode_start, p);

    if (mode_end - mode_start == 5 &&
        memcmp(mode_start, "cover", 5) == 0)
    {
        cfg->background_mode = DESKTOP_BG_MODE_COVER;
    }
    else
    {
        cfg->background_mode = DESKTOP_BG_MODE_NONE;
        return -1;
    }

    p = skip_space(p, end);
    if (p < end && *p != '#')
        return -1;
    return 0;
}

int desktop_cfg_load(const char *path, desktop_cfg_t *cfg)
{
    char buf[DESKTOP_CFG_MAX_BYTES + 1];
    int fd;
    unsigned long total = 0;
    const char *p;
    const char *end;
    int rc = 0;

    if (cfg == NULL)
        return -1;
    memset(cfg, 0, sizeof(*cfg));
    if (path == NULL)
        return -1;
    fd = open(path, O_RDONLY);
    if (fd < 0)
        return -1;
    while (total < DESKTOP_CFG_MAX_BYTES)
    {
        ssize_t n = read(fd, buf + total,
                         (unsigned long)(DESKTOP_CFG_MAX_BYTES - total));

        if (n < 0)
        {
            if (errno == EINTR)
                continue;
            close(fd);
            return -1;
        }
        if (n == 0)
            break;
        total += (unsigned long)n;
    }
    close(fd);
    buf[total] = '\0';

    p = buf;
    end = buf + total;
    while (p < end)
    {
        const char *line = p;
        const char *line_end;
        const char *eq;
        const char *key_end;

        while (p < end && *p != '\n')
            p++;
        line_end = p;
        if (p < end && *p == '\n')
            p++;
        if (line_end > line && line_end[-1] == '\r')
            line_end--;

        line = skip_space(line, line_end);
        if (line >= line_end || *line == '#')
            continue;
        eq = line;
        while (eq < line_end && *eq != '=')
            eq++;
        if (eq >= line_end)
            continue;
        key_end = trim_end(line, eq);
        if (!key_equals(line, key_end, "background"))
            continue;
        if (parse_background(eq + 1, line_end, cfg) != 0)
        {
            rc = -1;
            break;
        }
    }
    return rc;
}
