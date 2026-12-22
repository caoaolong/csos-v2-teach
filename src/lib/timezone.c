#include <timezone.h>
#include <system_defs.h>
#include <fcntl.h>
#include <unistd.h>

static int tz_space(char c)
{
    return c == ' ' || c == '\t' || c == '\r';
}

static char tz_lower(char c)
{
    if (c >= 'A' && c <= 'Z')
        return (char)(c - 'A' + 'a');
    return c;
}

static int tz_match_prefix(const char *s, unsigned long *i, unsigned long n,
                           const char *p)
{
    unsigned long k = 0;

    while (p[k] != '\0')
    {
        if (*i + k >= n || tz_lower(s[*i + k]) != p[k])
            return 0;
        k++;
    }
    *i += k;
    return 1;
}

int csos_timezone_parse(const char *s, int *out_minutes)
{
    unsigned long n = 0;
    unsigned long i = 0;
    int sign = 1;
    int hours = 0;
    int mins = 0;
    int hd = 0;
    int md = 0;

    if (s == NULL || out_minutes == NULL)
        return -1;
    while (s[n] != '\0')
        n++;
    while (i < n && tz_space(s[i]))
        i++;
    while (n > i && tz_space(s[n - 1]))
        n--;
    if (i >= n)
        return -1;
    if (tz_match_prefix(s, &i, n, "utc") ||
        tz_match_prefix(s, &i, n, "gmt"))
    {
        while (i < n && tz_space(s[i]))
            i++;
    }
    if (i < n && (s[i] == '+' || s[i] == '-'))
    {
        sign = s[i] == '-' ? -1 : 1;
        i++;
    }
    while (i < n && s[i] >= '0' && s[i] <= '9')
    {
        if (hd >= 2)
            return -1;
        hours = hours * 10 + (s[i] - '0');
        hd++;
        i++;
    }
    if (hd == 0)
        return -1;
    if (i < n && s[i] == ':')
    {
        i++;
        while (i < n && s[i] >= '0' && s[i] <= '9')
        {
            if (md >= 2)
                return -1;
            mins = mins * 10 + (s[i] - '0');
            md++;
            i++;
        }
        if (md == 0)
            return -1;
    }
    while (i < n && tz_space(s[i]))
        i++;
    if (i != n || mins >= 60)
        return -1;
    {
        int total = sign * (hours * 60 + mins);

        if (total < CSOS_TZ_MIN_MINUTES || total > CSOS_TZ_MAX_MINUTES)
            return -1;
        *out_minutes = total;
    }
    return 0;
}

void csos_timezone_format(int minutes, char *out, unsigned long cap)
{
    char tmp[12];
    unsigned long n = 0;
    unsigned long i = 0;
    int sign = '+';
    int hh;
    int mm;

    if (out == NULL || cap == 0)
        return;
    if (minutes < 0)
    {
        sign = '-';
        minutes = -minutes;
    }
    hh = minutes / 60;
    mm = minutes % 60;
    tmp[n++] = (char)sign;
    tmp[n++] = (char)('0' + (hh / 10) % 10);
    tmp[n++] = (char)('0' + hh % 10);
    tmp[n++] = ':';
    tmp[n++] = (char)('0' + (mm / 10) % 10);
    tmp[n++] = (char)('0' + mm % 10);
    while (i < n && i + 1 < cap)
    {
        out[i] = tmp[i];
        i++;
    }
    out[i] = '\0';
}

int csos_timezone_load(void)
{
    char buf[256];
    unsigned long n = 0;
    unsigned long i = 0;
    int fd;
    int minutes = CSOS_TZ_DEFAULT_MINUTES;

    fd = open(CSOS_SYSTEM_CFG_PATH, O_RDONLY);
    if (fd < 0)
        return minutes;
    for (;;)
    {
        long r = read(fd, buf + n, sizeof(buf) - 1 - n);

        if (r <= 0)
            break;
        n += (unsigned long)r;
        if (n + 1 >= sizeof(buf))
            break;
    }
    close(fd);
    buf[n] = '\0';
    while (i < n)
    {
        unsigned long ls = i;
        unsigned long le = i;
        unsigned long eq;

        while (le < n && buf[le] != '\n')
            le++;
        while (ls < le && tz_space(buf[ls]))
            ls++;
        while (le > ls && tz_space(buf[le - 1]))
            le--;
        eq = ls;
        while (eq < le && buf[eq] != '=')
            eq++;
        if (ls < le && buf[ls] != '#' && eq < le && eq - ls == 8 &&
            buf[ls] == 't' && buf[ls + 1] == 'i' && buf[ls + 2] == 'm' &&
            buf[ls + 3] == 'e' && buf[ls + 4] == 'z' && buf[ls + 5] == 'o' &&
            buf[ls + 6] == 'n' && buf[ls + 7] == 'e')
        {
            char val[32];
            unsigned long vl = le - eq - 1;
            unsigned long k;

            if (vl >= sizeof(val))
                vl = sizeof(val) - 1;
            for (k = 0; k < vl; k++)
                val[k] = buf[eq + 1 + k];
            val[vl] = '\0';
            {
                int parsed;

                if (csos_timezone_parse(val, &parsed) == 0)
                    minutes = parsed;
            }
        }
        i = le < n ? le + 1 : n;
    }
    return minutes;
}