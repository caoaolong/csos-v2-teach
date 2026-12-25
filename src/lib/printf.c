#include "stdio.h"
#include "stdlib.h"
#include "string.h"
#include "errno.h"
#include "unistd.h"

typedef void (*fmt_put_t)(void *ctx, char c);

struct out_ctx
{
    char *buf;
    size_t cap;
    size_t len;
};

static void out_char(void *ctx, char c)
{
    struct out_ctx *o = (struct out_ctx *)ctx;

    if (o->cap > 0 && o->len + 1 < o->cap)
        o->buf[o->len] = c;
    o->len++;
}

struct str_buf
{
    char tmp[128];
    size_t n;
    size_t cap;
};

static void sb_put(struct str_buf *sb, char c)
{
    if (sb->n < sb->cap)
        sb->tmp[sb->n] = c;
    sb->n++;
}

static void sb_pad(struct str_buf *sb, char c, int count)
{
    while (count-- > 0)
        sb_put(sb, c);
}

static void sb_puts(struct str_buf *sb, const char *s)
{
    while (*s != '\0')
        sb_put(sb, *s++);
}

static const char *base_digits(int base, int upper)
{
    static const char lo[] = "0123456789abcdef";
    static const char hi[] = "0123456789ABCDEF";

    (void)base;
    return upper ? hi : lo;
}

static int utoa_base(unsigned long long v, int base, int upper, char *out)
{
    const char *dig = base_digits(base, upper);
    char rev[64];
    int n = 0;
    int i;

    if (v == 0)
        rev[n++] = '0';
    while (v > 0 && n < 64)
    {
        rev[n++] = dig[v % (unsigned)base];
        v /= (unsigned)base;
    }
    for (i = 0; i < n; i++)
        out[i] = rev[n - 1 - i];
    out[n] = '\0';
    return n;
}

static void emit_padded(fmt_put_t put, void *ctx, struct str_buf *sb,
                        const char *prefix, const char *digits, int n,
                        int width, int precision, int left, int zero,
                        int is_negative)
{
    int total = (int)sb->n;
    int pad;
    int zero_count = 0;
    int i;

    if (precision >= 0 && precision > n)
        zero_count = precision - n;
    total = (int)sb->n + n + zero_count;
    if (is_negative)
        total++;
    pad = width > total ? width - total : 0;
    if (!left && !zero)
        for (i = 0; i < pad; i++)
            put(ctx, ' ');
    for (i = 0; i < (int)sb->n; i++)
        put(ctx, sb->tmp[i]);
    if (is_negative)
        put(ctx, '-');
    if (!left && zero)
        for (i = 0; i < pad; i++)
            put(ctx, '0');
    for (i = 0; i < zero_count; i++)
        put(ctx, '0');
    for (i = 0; i < n; i++)
        put(ctx, digits[i]);
    if (left)
        for (i = 0; i < pad; i++)
            put(ctx, ' ');
}

typedef enum
{
    LEN_INT = 0,
    LEN_SHORT = 1,
    LEN_CHAR = 2,
    LEN_LONG = 3,
    LEN_LLONG = 4,
    LEN_SIZE = 5,
    LEN_PTRDIFF = 6
} fmt_len_t;

int __csos_vformat(fmt_put_t put, void *ctx, const char *fmt, va_list ap)
{
    int total = 0;

    while (*fmt != '\0')
    {
        int left = 0;
        int plus = 0;
        int space = 0;
        int alt = 0;
        int zero = 0;
        int width = 0;
        int precision = -1;
        int length = LEN_INT; /* length modifier for va_arg */
        char spec;

        if (*fmt != '%')
        {
            put(ctx, *fmt++);
            total++;
            continue;
        }
        fmt++;
        for (;;)
        {
            if (*fmt == '-')
                left = 1;
            else if (*fmt == '+')
                plus = 1;
            else if (*fmt == ' ')
                space = 1;
            else if (*fmt == '#')
                alt = 1;
            else if (*fmt == '0')
                zero = 1;
            else
                break;
            fmt++;
        }
        if (*fmt == '*')
        {
            width = va_arg(ap, int);
            fmt++;
            if (width < 0)
            {
                left = 1;
                width = -width;
            }
        }
        else
        {
            while (*fmt >= '0' && *fmt <= '9')
            {
                width = width * 10 + (*fmt - '0');
                fmt++;
            }
        }
        if (*fmt == '.')
        {
            fmt++;
            precision = 0;
            if (*fmt == '*')
            {
                precision = va_arg(ap, int);
                fmt++;
                if (precision < 0)
                    precision = -1;
            }
            else
            {
                while (*fmt >= '0' && *fmt <= '9')
                {
                    precision = precision * 10 + (*fmt - '0');
                    fmt++;
                }
            }
        }
        for (;;)
        {
            if (*fmt == 'h')
            {
                fmt++;
                if (*fmt == 'h')
                {
                    fmt++;
                    length = LEN_CHAR;
                }
                else
                {
                    length = LEN_SHORT;
                }
            }
            else if (*fmt == 'l')
            {
                fmt++;
                if (*fmt == 'l')
                {
                    fmt++;
                    length = LEN_LLONG;
                }
                else
                {
                    length = LEN_LONG;
                }
            }
            else if (*fmt == 'z')
            {
                length = LEN_SIZE;
                fmt++;
            }
            else if (*fmt == 't')
            {
                length = LEN_PTRDIFF;
                fmt++;
            }
            else if (*fmt == 'j')
            {
                length = LEN_LLONG;
                fmt++;
            }
            else
            {
                break;
            }
        }
        spec = *fmt;
        if (spec == '\0')
            break;
        fmt++;
        if (spec == '%')
        {
            put(ctx, '%');
            total++;
            continue;
        }
        if (spec == 'c')
        {
            char c = (char)va_arg(ap, int);

            if (!left)
                for (int i = 1; i < width; i++, total++)
                    put(ctx, ' ');
            put(ctx, c);
            total++;
            if (left)
                for (int i = 1; i < width; i++, total++)
                    put(ctx, ' ');
            continue;
        }
        if (spec == 's')
        {
            const char *s = va_arg(ap, const char *);
            int len;
            int pad;

            if (s == NULL)
                s = "(null)";
            len = (int)strlen(s);
            if (precision >= 0 && precision < len)
                len = precision;
            pad = width > len ? width - len : 0;
            if (!left)
                for (int i = 0; i < pad; i++, total++)
                    put(ctx, ' ');
            for (int i = 0; i < len; i++, total++)
                put(ctx, s[i]);
            if (left)
                for (int i = 0; i < pad; i++, total++)
                    put(ctx, ' ');
            continue;
        }
        if (spec == 'n')
        {
            void *ptr = va_arg(ap, void *);

            if (ptr != NULL)
                *(int *)ptr = total;
            continue;
        }
        if (spec == 'd' || spec == 'i' || spec == 'u' || spec == 'o' ||
            spec == 'x' || spec == 'X' || spec == 'p')
        {
            unsigned long long uv;
            int neg = 0;
            const char *digits = base_digits(16, spec == 'X');
            char num[80];
            int n;
            int base = 10;
            struct str_buf sb;

            sb.n = 0;
            sb.cap = sizeof(sb.tmp);
            if (spec == 'p')
            {
                uv = (unsigned long long)(unsigned long)va_arg(ap, void *);
                base = 16;
                alt = 1;
            }
            else if (spec == 'u')
                base = 10;
            else if (spec == 'o')
                base = 8;
            else if (spec == 'x' || spec == 'X')
                base = 16;
            if (spec == 'd' || spec == 'i')
            {
                long long sv;

                if (length == LEN_LLONG)
                    sv = va_arg(ap, long long);
                else if (length == LEN_LONG)
                    sv = va_arg(ap, long);
                else if (length == LEN_SIZE)
                    sv = (long long)va_arg(ap, size_t);
                else if (length == LEN_PTRDIFF)
                    sv = (long long)va_arg(ap, ptrdiff_t);
                else if (length == LEN_SHORT)
                    sv = (short)va_arg(ap, int);
                else if (length == LEN_CHAR)
                    sv = (signed char)va_arg(ap, int);
                else
                    sv = va_arg(ap, int);
                if (sv < 0)
                {
                    neg = 1;
                    uv = (unsigned long long)(-(sv + 1)) + 1ULL;
                }
                else
                {
                    uv = (unsigned long long)sv;
                }
            }
            else
            {
                if (length == LEN_LLONG)
                    uv = va_arg(ap, unsigned long long);
                else if (length == LEN_LONG)
                    uv = va_arg(ap, unsigned long);
                else if (length == LEN_SIZE)
                    uv = (unsigned long long)va_arg(ap, size_t);
                else if (length == LEN_PTRDIFF)
                    uv = (unsigned long long)va_arg(ap, ptrdiff_t);
                else if (length == LEN_SHORT)
                    uv = (unsigned short)va_arg(ap, unsigned int);
                else if (length == LEN_CHAR)
                    uv = (unsigned char)va_arg(ap, unsigned int);
                else
                    uv = va_arg(ap, unsigned int);
            }
            if (spec != 'p' && base == 16 && !alt)
                digits = base_digits(16, spec == 'X');
            if (precision == 0 && uv == 0)
                n = 0;
            else
                n = utoa_base(uv, base, spec == 'X', num);
            (void)digits;
            if (alt && (spec == 'x' || spec == 'X'))
            {
                if (uv != 0)
                {
                    sb_put(&sb, '0');
                    sb_put(&sb, spec == 'X' ? 'X' : 'x');
                }
            }
            else if (alt && spec == 'o')
            {
                if (n == 0 || num[0] != '0')
                    sb_put(&sb, '0');
            }
            else if (alt && spec == 'p')
            {
                sb_put(&sb, '0');
                sb_put(&sb, 'x');
            }
            if ((plus || space) && !neg && (spec == 'd' || spec == 'i'))
            {
                sb_put(&sb, plus ? '+' : ' ');
            }
            emit_padded(put, ctx, &sb, NULL, num, n, width, precision,
                        left, zero, neg);
            {
                int outn = (int)sb.n + n + (neg ? 1 : 0);
                int zc = 0;
                int pad;

                if (precision > n)
                    zc = precision - n;
                outn += zc;
                pad = width > outn ? width - outn : 0;
                total += outn + pad;
            }
            continue;
        }
        if (spec == 'f' || spec == 'F' || spec == 'e' || spec == 'E' ||
            spec == 'g' || spec == 'G')
        {
            double v = va_arg(ap, double);
            char buf[64];
            int n;
            int prec = precision >= 0 ? precision : 6;
            long long ip = (long long)v;
            unsigned long long frac = 0;
            double fv = v < 0 ? -v : v;
            int neg = v < 0;
            int i;

            if (prec > 12)
                prec = 12;
            {
                double f = fv - (double)(long long)fv;

                for (i = 0; i < prec; i++)
                    f *= 10.0;
                frac = (unsigned long long)(f + 0.5);
            }
            {
                int pos = 0;
                char num[64];

                n = utoa_base((unsigned long long)(neg ? -ip : ip), 10, 0,
                              num);
                if (neg)
                    buf[pos++] = '-';
                for (i = 0; i < n; i++)
                    buf[pos++] = num[i];
                if (prec > 0)
                {
                    buf[pos++] = '.';
                    {
                        char fracbuf[16];
                        int fn = utoa_base(frac, 10, 0, fracbuf);
                        int zeros = prec - fn;

                        while (zeros-- > 0)
                            buf[pos++] = '0';
                        for (i = 0; i < fn; i++)
                            buf[pos++] = fracbuf[i];
                    }
                }
                n = pos;
            }
            if (spec == 'g' || spec == 'G')
            {
                while (n > 1 && buf[n - 1] == '0')
                    n--;
                if (n > 1 && buf[n - 1] == '.')
                    n--;
            }
            {
                int pad = width > n ? width - n : 0;
                int i2;

                if (!left)
                    for (i2 = 0; i2 < pad; i2++, total++)
                        put(ctx, zero ? '0' : ' ');
                for (i2 = 0; i2 < n; i2++, total++)
                    put(ctx, buf[i2]);
                if (left)
                    for (i2 = 0; i2 < pad; i2++, total++)
                        put(ctx, ' ');
            }
            continue;
        }
        put(ctx, '%');
        put(ctx, spec);
        total += 2;
    }
    return total;
}

int vsnprintf(char *str, size_t size, const char *fmt, va_list ap)
{
    struct out_ctx ctx;
    int n;

    ctx.buf = str;
    ctx.cap = size;
    ctx.len = 0;
    n = __csos_vformat(out_char, &ctx, fmt, ap);
    if (str != NULL && size > 0)
    {
        size_t at = ctx.len < size ? ctx.len : size - 1;

        str[at] = '\0';
    }
    return n;
}

int snprintf(char *str, size_t size, const char *fmt, ...)
{
    va_list ap;
    int n;

    va_start(ap, fmt);
    n = vsnprintf(str, size, fmt, ap);
    va_end(ap);
    return n;
}

int vsprintf(char *str, const char *fmt, va_list ap)
{
    return vsnprintf(str, (size_t)-1 / 2, fmt, ap);
}

int sprintf(char *str, const char *fmt, ...)
{
    va_list ap;
    int n;

    va_start(ap, fmt);
    n = vsnprintf(str, (size_t)-1 / 2, fmt, ap);
    va_end(ap);
    return n;
}

void perror(const char *s)
{
    int e = errno;

    if (s != NULL && s[0] != '\0')
    {
        fputs(s, stderr);
        fputs(": ", stderr);
    }
    fputs(strerror(e), stderr);
    fputs("\n", stderr);
    (void)fflush(stderr);
}

int remove(const char *path)
{
    if (unlink(path) == 0)
        return 0;
    if (errno == EISDIR)
        return rmdir(path);
    return -1;
}

void __assert_fail(const char *expr, const char *file,
                   unsigned int line, const char *func)
{
    fprintf(stderr, "%s:%u: %s: Assertion `%s' failed.\n",
            file ? file : "?", line, func ? func : "?", expr ? expr : "?");
    (void)fflush(stderr);
    abort();
}
