#include <lang.h>
#include <system_defs.h>
#include <fcntl.h>
#include <unistd.h>
#include <errno.h>

static int lang_parse_value(const char *s, unsigned long n)
{
    unsigned long i = 0;
    char c0;
    char c1;

    while (i < n && (s[i] == ' ' || s[i] == '\t' || s[i] == '\r'))
        i++;
    while (n > i && (s[n - 1] == ' ' || s[n - 1] == '\t' ||
                     s[n - 1] == '\r'))
        n--;
    if (n - i < 2)
        return CSOS_LANG_EN;
    c0 = s[i];
    c1 = s[i + 1];
    if (c0 >= 'A' && c0 <= 'Z')
        c0 = (char)(c0 - 'A' + 'a');
    if (c1 >= 'A' && c1 <= 'Z')
        c1 = (char)(c1 - 'A' + 'a');
    if ((c0 == 'z' && c1 == 'h') || (c0 == 'c' && c1 == 'n'))
        return CSOS_LANG_ZH;
    return CSOS_LANG_EN;
}

int csos_lang_load(void)
{
    char buf[256];
    unsigned long n = 0;
    unsigned long i = 0;
    int fd;
    int lang = CSOS_LANG_EN;

    fd = open(CSOS_SYSTEM_CFG_PATH, O_RDONLY);
    if (fd < 0)
        return lang;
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
        while (ls < le && (buf[ls] == ' ' || buf[ls] == '\t' ||
                           buf[ls] == '\r'))
            ls++;
        while (le > ls && (buf[le - 1] == ' ' || buf[le - 1] == '\t' ||
                           buf[le - 1] == '\r'))
            le--;
        eq = ls;
        while (eq < le && buf[eq] != '=')
            eq++;
        if (ls < le && buf[ls] != '#' && eq < le && eq - ls == 8 &&
            buf[ls] == 'l' && buf[ls + 1] == 'a' && buf[ls + 2] == 'n' &&
            buf[ls + 3] == 'g' && buf[ls + 4] == 'u' && buf[ls + 5] == 'a' &&
            buf[ls + 6] == 'g' && buf[ls + 7] == 'e')
            lang = lang_parse_value(buf + eq + 1, le - eq - 1);
        i = le < n ? le + 1 : n;
    }
    return lang;
}
