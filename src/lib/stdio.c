#include "unistd.h"
#include "string.h"
#include "stdio.h"

#define PRINT_CHUNK 512

static char g_chunk[PRINT_CHUNK];
static unsigned long g_chunk_n;

static int chunk_flush()
{
    long w;

    if (g_chunk_n == 0)
        return 0;
    w = write(STDOUT_FILENO, g_chunk, g_chunk_n);
    g_chunk_n = 0;
    return w < 0 ? -1 : 0;
}

static int chunk_putc(char c)
{
    if (g_chunk_n == PRINT_CHUNK && chunk_flush() != 0)
        return -1;
    g_chunk[g_chunk_n++] = c;
    return 0;
}

static int chunk_puts(const char *s, unsigned long n)
{
    unsigned long i;

    for (i = 0; i < n; i++)
        if (chunk_putc(s[i]) != 0)
            return -1;
    return 0;
}

static int fmt_uint(char *buf, unsigned long long v, int base, int upper)
{
    static const char dig_lo[] = "0123456789abcdef";
    static const char dig_hi[] = "0123456789ABCDEF";
    const char *dig = upper ? dig_hi : dig_lo;
    char rev[32];
    int n = 0;
    int i = 0;

    if (v == 0)
        rev[n++] = '0';
    while (v > 0 && n < 32)
    {
        rev[n++] = dig[v % (unsigned)base];
        v /= (unsigned)base;
    }
    while (n > 0)
        buf[i++] = rev[--n];
    return i;
}

int vprintf(const char *fmt, va_list ap)
{
    long total = 0;
    char tmp[32];
    int n;

    if (fmt == NULL)
        return -1;
    for (; *fmt != '\0'; fmt++)
    {
        if (*fmt != '%')
        {
            if (chunk_putc(*fmt) != 0)
                goto fail;
            total++;
            continue;
        }
        fmt++;
        {
            int longs = 0;

            while (*fmt == 'l')
            {
                longs++;
                fmt++;
            }
            switch (*fmt)
            {
            case '\0':
                goto done;
            case '%':
                if (chunk_putc('%') != 0)
                    goto fail;
                total++;
                break;
            case 'c':
            {
                char ch = (char)va_arg(ap, int);

                if (chunk_putc(ch) != 0)
                    goto fail;
                total++;
                break;
            }
            case 's':
            {
                const char *s = va_arg(ap, const char *);

                if (s == NULL)
                    s = "(null)";
                if (chunk_puts(s, strlen(s)) != 0)
                    goto fail;
                total += (long)strlen(s);
                break;
            }
            case 'd':
            case 'i':
            {
                long long v;

                if (longs >= 2)
                    v = va_arg(ap, long long);
                else if (longs == 1)
                    v = va_arg(ap, long);
                else
                    v = va_arg(ap, int);
                if (v < 0)
                {
                    if (chunk_putc('-') != 0)
                        goto fail;
                    total++;
                    v = -v;
                }
                n = fmt_uint(tmp, (unsigned long long)v, 10, 0);
                if (chunk_puts(tmp, (unsigned long)n) != 0)
                    goto fail;
                total += n;
                break;
            }
            case 'u':
            case 'x':
            case 'X':
            case 'o':
            case 'p':
            {
                unsigned long long v;
                int base = 10;
                int upper = 0;

                if (*fmt == 'x' || *fmt == 'p')
                    base = 16;
                else if (*fmt == 'X')
                {
                    base = 16;
                    upper = 1;
                }
                else if (*fmt == 'o')
                    base = 8;
                if (*fmt == 'p')
                    v = (unsigned long long)(unsigned long)va_arg(ap, void *);
                else if (longs >= 2)
                    v = va_arg(ap, unsigned long long);
                else if (longs == 1)
                    v = va_arg(ap, unsigned long);
                else
                    v = va_arg(ap, unsigned int);
                if (*fmt == 'p')
                {
                    if (chunk_puts("0x", 2) != 0)
                        goto fail;
                    total += 2;
                }
                n = fmt_uint(tmp, v, base, upper);
                if (chunk_puts(tmp, (unsigned long)n) != 0)
                    goto fail;
                total += n;
                break;
            }
            default:
                /* 未知转换：原样输出 % 与该字符 */
                if (chunk_putc('%') != 0)
                    goto fail;
                if (chunk_putc(*fmt) != 0)
                    goto fail;
                total += 2;
                break;
            }
        }
    }
done:
    if (chunk_flush() != 0)
        return -1;
    return (int)total;
fail:
    chunk_flush();
    return -1;
}

int printf(const char *fmt, ...)
{
    va_list ap;
    int r;

    va_start(ap, fmt);
    r = vprintf(fmt, ap);
    va_end(ap);
    return r;
}

/* 前缀先进缓冲，vprintf 续接消息并在结尾一次冲刷：
 * 整行（含颜色、模块名）单 write 原子上串口 */
static int log_vstatus(int ok, const char *mod, const char *fmt, va_list ap)
{
    int n = 0;

    if (chunk_puts("[", 1) != 0)
        return -1;
    {
        const char *tag = ok ? "\x1b[32mSUCCESS\x1b[0m"
                             : "\x1b[31mFAILURE\x1b[0m";

        if (chunk_puts(tag, strlen(tag)) != 0)
            return -1;
    }
    if (chunk_puts("] ", 2) != 0)
        return -1;
    if (mod == NULL)
        mod = "?";
    while (mod[n] != '\0' && n < 31)
    {
        char c = mod[n];

        if (chunk_putc((c >= 'a' && c <= 'z') ? (char)(c - ('a' - 'A')) : c) != 0)
            return -1;
        n++;
    }
    if (chunk_puts(": ", 2) != 0)
        return -1;
    return vprintf(fmt, ap);
}

int log_success(const char *mod, const char *fmt, ...)
{
    va_list ap;
    int r;

    va_start(ap, fmt);
    r = log_vstatus(1, mod, fmt, ap);
    va_end(ap);
    return r;
}

int log_failure(const char *mod, const char *fmt, ...)
{
    va_list ap;
    int r;

    va_start(ap, fmt);
    r = log_vstatus(0, mod, fmt, ap);
    va_end(ap);
    return r;
}
