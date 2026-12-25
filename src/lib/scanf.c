#include "stdio.h"
#include "stdlib.h"
#include "string.h"
#include "ctype.h"
#include "errno.h"

static int scan_isspace(int c)
{
    return c == ' ' || c == '\t' || c == '\n' || c == '\r' || c == '\f' ||
           c == '\v';
}

int vsscanf(const char *str, const char *fmt, va_list ap)
{
    const char *s = str;
    int count = 0;

    if (s == NULL || fmt == NULL)
        return EOF;
    while (*fmt != '\0')
    {
        if (scan_isspace((unsigned char)*fmt))
        {
            while (scan_isspace((unsigned char)*s))
                s++;
            fmt++;
            continue;
        }
        if (*fmt != '%')
        {
            if (*s != *fmt)
                return count;
            s++;
            fmt++;
            continue;
        }
        fmt++;
        if (*fmt == '%')
        {
            if (*s != '%')
                return count;
            s++;
            fmt++;
            continue;
        }
        {
            int suppress = 0;
            int width = 0;
            int length = 0;
            int base = 10;
            int is_signed = 0;
            int spec;

            if (*fmt == '*')
            {
                suppress = 1;
                fmt++;
            }
            while (*fmt >= '0' && *fmt <= '9')
            {
                width = width * 10 + (*fmt - '0');
                fmt++;
            }
            while (*fmt == 'h' || *fmt == 'l' || *fmt == 'z' ||
                   *fmt == 't' || *fmt == 'j')
            {
                if (*fmt == 'l')
                    length = (length == 1 ? 2 : 1);
                else if (*fmt == 'h')
                    length = 1;
                else
                    length = 2;
                fmt++;
            }
            spec = *fmt;
            if (spec == '\0')
                break;
            fmt++;
            if (spec == 'c')
            {
                int n = width > 0 ? width : 1;
                char *out = suppress ? NULL : va_arg(ap, char *);

                while (n-- > 0)
                {
                    if (*s == '\0')
                        return count;
                    if (out != NULL)
                        *out++ = *s;
                    s++;
                }
                if (!suppress)
                    count++;
                continue;
            }
            if (spec == 's')
            {
                char *out = suppress ? NULL : va_arg(ap, char *);
                int n = 0;

                while (scan_isspace((unsigned char)*s))
                    s++;
                if (*s == '\0')
                    return count;
                while (*s != '\0' && !scan_isspace((unsigned char)*s) &&
                       (width == 0 || n < width))
                {
                    if (out != NULL)
                        out[n] = *s;
                    n++;
                    s++;
                }
                if (out != NULL)
                    out[n] = '\0';
                if (!suppress)
                    count++;
                continue;
            }
            if (spec == '[')
            {
                unsigned char set[256];
                int invert = 0;
                int n = 0;
                const char *p = fmt;
                char *out = suppress ? NULL : va_arg(ap, char *);

                memset(set, 0, sizeof(set));
                if (*p == '^')
                {
                    invert = 1;
                    p++;
                }
                if (*p == ']')
                {
                    set[(unsigned char)']'] = 1;
                    p++;
                }
                while (*p != '\0' && *p != ']')
                {
                    unsigned char first = (unsigned char)*p++;

                    if (*p == '-' && p[1] != '\0' && p[1] != ']')
                    {
                        unsigned char last = (unsigned char)p[1];
                        unsigned char ch;

                        p += 2;
                        if (first <= last)
                        {
                            for (ch = first;; ch++)
                            {
                                set[ch] = 1;
                                if (ch == last)
                                    break;
                            }
                        }
                        else
                        {
                            for (ch = last;; ch++)
                            {
                                set[ch] = 1;
                                if (ch == first)
                                    break;
                            }
                        }
                    }
                    else
                    {
                        set[first] = 1;
                    }
                }
                if (*p == ']')
                    p++;
                fmt = p;
                while (*s != '\0' && (width == 0 || n < width))
                {
                    unsigned char c = (unsigned char)*s;

                    if (!!set[c] == !!invert)
                        break;
                    if (out != NULL)
                        out[n] = (char)c;
                    n++;
                    s++;
                }
                if (n == 0)
                    return count;
                if (out != NULL)
                    out[n] = '\0';
                if (!suppress)
                    count++;
                continue;
            }
            if (spec == 'd' || spec == 'i' || spec == 'u' || spec == 'o' ||
                spec == 'x' || spec == 'X' || spec == 'p')
            {
                char *end;
                const char *start;
                unsigned long long v;
                char *out;

                while (scan_isspace((unsigned char)*s))
                    s++;
                if (*s == '\0')
                    return count;
                if (spec == 'x' || spec == 'X' || spec == 'p')
                    base = 16;
                else if (spec == 'o')
                    base = 8;
                else if (spec == 'i')
                    base = 0;
                if (spec == 'd' || spec == 'i')
                    is_signed = 1;
                start = s;
                if (*s == '+' || *s == '-')
                    s++;
                while (*s != '\0')
                {
                    int c = (unsigned char)*s;
                    int d;

                    if (base == 0)
                    {
                        if (c >= '0' && c <= '9')
                            d = c - '0';
                        else if (c >= 'a' && c <= 'f')
                            d = c - 'a' + 10;
                        else if (c >= 'A' && c <= 'F')
                            d = c - 'A' + 10;
                        else
                            d = -1;
                        if (d < 0 || d > 15)
                            break;
                    }
                    else
                    {
                        d = (c >= '0' && c <= '9') ? c - '0'
                          : (c >= 'a' && c <= 'f') ? c - 'a' + 10
                          : (c >= 'A' && c <= 'F') ? c - 'A' + 10 : -1;
                        if (d < 0 || d >= base)
                            break;
                    }
                    s++;
                }
                if (s == start || (s == start + 1 && (*start == '+' ||
                                                       *start == '-')))
                {
                    s = start;
                    return count;
                }
                if (base == 0)
                    base = 10;
                v = strtoull(start, &end, base);
                s = end;
                (void)is_signed;
                if (!suppress)
                {
                    if (spec == 'p')
                    {
                        *va_arg(ap, void **) =
                            (void *)(unsigned long)v;
                    }
                    else if (spec == 'd' || spec == 'i')
                    {
                        if (length == 2)
                            *va_arg(ap, long long *) = (long long)v;
                        else if (length == 1)
                            *va_arg(ap, long *) = (long)v;
                        else
                            *va_arg(ap, int *) = (int)v;
                    }
                    else if (length == 2)
                        *va_arg(ap, unsigned long long *) = v;
                    else if (length == 1)
                        *va_arg(ap, unsigned long *) = (unsigned long)v;
                    else
                        *va_arg(ap, unsigned int *) = (unsigned int)v;
                    count++;
                }
                continue;
            }
            return count;
        }
    }
    return count;
}

int sscanf(const char *str, const char *fmt, ...)
{
    va_list ap;
    int r;

    va_start(ap, fmt);
    r = vsscanf(str, fmt, ap);
    va_end(ap);
    return r;
}

int vfscanf(FILE *stream, const char *fmt, va_list ap)
{
    char buf[512];
    char *p = buf;
    int c;

    if (stream == NULL)
        return EOF;
    while ((size_t)(p - buf) + 1 < sizeof(buf))
    {
        c = fgetc(stream);
        if (c == EOF)
            break;
        *p++ = (char)c;
        if (c == '\n')
            break;
    }
    *p = '\0';
    return vsscanf(buf, fmt, ap);
}

int fscanf(FILE *stream, const char *fmt, ...)
{
    va_list ap;
    int r;

    va_start(ap, fmt);
    r = vfscanf(stream, fmt, ap);
    va_end(ap);
    return r;
}

int scanf(const char *fmt, ...)
{
    va_list ap;
    int r;

    va_start(ap, fmt);
    r = vfscanf(stdin, fmt, ap);
    va_end(ap);
    return r;
}
