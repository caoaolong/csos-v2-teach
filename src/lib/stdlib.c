#include "stdlib.h"
#include "errno.h"
#include "string.h"
#include "inttypes.h"
#include "unistd.h"

static int digit_val(int c)
{
    if (c >= '0' && c <= '9')
        return c - '0';
    if (c >= 'a' && c <= 'z')
        return c - 'a' + 10;
    if (c >= 'A' && c <= 'Z')
        return c - 'A' + 10;
    return -1;
}

static unsigned long long parse_uint(const char *nptr, char **endptr,
                                     int base, int *neg_out,
                                     unsigned long long *out)
{
    const char *s = nptr;
    int neg = 0;
    int any = 0;
    unsigned long long v = 0;
    int overflow = 0;

    if (s == NULL)
        s = "";
    while (*s == ' ' || *s == '\t' || *s == '\n' || *s == '\r' ||
           *s == '\v' || *s == '\f')
        s++;
    if (*s == '+' || *s == '-')
    {
        neg = (*s == '-');
        s++;
    }
    if ((base == 0 || base == 16) && s[0] == '0' &&
        (s[1] == 'x' || s[1] == 'X'))
    {
        s += 2;
        base = 16;
    }
    else if (base == 0)
    {
        if (*s == '0')
            base = 8;
        else
            base = 10;
    }
    if (base < 2 || base > 36)
    {
        if (endptr != NULL)
            *endptr = (char *)nptr;
        if (neg_out != NULL)
            *neg_out = 0;
        *out = 0;
        return 0;
    }
    for (;;)
    {
        int d = digit_val((unsigned char)*s);

        if (d < 0 || d >= base)
            break;
        any = 1;
        if (v > (0xffffffffffffffffULL - (unsigned long long)d) /
                    (unsigned long long)base)
            overflow = 1;
        else
            v = v * (unsigned long long)base + (unsigned long long)d;
        s++;
    }
    if (!any)
    {
        if (endptr != NULL)
            *endptr = (char *)nptr;
        if (neg_out != NULL)
            *neg_out = 0;
        *out = 0;
        return 0;
    }
    if (endptr != NULL)
        *endptr = (char *)s;
    if (neg_out != NULL)
        *neg_out = neg;
    if (overflow)
        errno = ERANGE;
    *out = v;
    return 1;
}

long strtol(const char *nptr, char **endptr, int base)
{
    unsigned long long v;
    int neg = 0;

    errno = 0;
    if (!parse_uint(nptr, endptr, base, &neg, &v))
        return 0;
    if (neg)
    {
        if (v > 0x8000000000000000ULL)
        {
            errno = ERANGE;
            return (-9223372036854775807L - 1L);
        }
        return (long)(-(long long)v);
    }
    if (v > 0x7fffffffffffffffULL)
    {
        errno = ERANGE;
        return 9223372036854775807L;
    }
    return (long)v;
}

unsigned long strtoul(const char *nptr, char **endptr, int base)
{
    unsigned long long v;
    int neg = 0;

    errno = 0;
    if (!parse_uint(nptr, endptr, base, &neg, &v))
        return 0;
    if (neg && v != 0)
    {
        if (v > 0x8000000000000000ULL)
        {
            errno = ERANGE;
            return 18446744073709551615UL;
        }
        return (unsigned long)(-(long long)v);
    }
    return (unsigned long)v;
}

long long strtoll(const char *nptr, char **endptr, int base)
{
    unsigned long long v;
    int neg = 0;

    errno = 0;
    if (!parse_uint(nptr, endptr, base, &neg, &v))
        return 0;
    if (neg)
    {
        if (v > 0x8000000000000000ULL)
        {
            errno = ERANGE;
            return (-9223372036854775807LL - 1LL);
        }
        return -(long long)v;
    }
    if (v > 0x7fffffffffffffffULL)
    {
        errno = ERANGE;
        return 9223372036854775807LL;
    }
    return (long long)v;
}

unsigned long long strtoull(const char *nptr, char **endptr, int base)
{
    unsigned long long v;
    int neg = 0;

    errno = 0;
    if (!parse_uint(nptr, endptr, base, &neg, &v))
        return 0;
    if (neg && v != 0)
    {
        if (v > 0x8000000000000000ULL)
        {
            errno = ERANGE;
            return 18446744073709551615ULL;
        }
        return (unsigned long long)(-(long long)v);
    }
    return v;
}

intmax_t strtoimax(const char *nptr, char **endptr, int base)
{
    return (intmax_t)strtoll(nptr, endptr, base);
}

uintmax_t strtoumax(const char *nptr, char **endptr, int base)
{
    return (uintmax_t)strtoull(nptr, endptr, base);
}

int atoi(const char *nptr)
{
    return (int)strtol(nptr, NULL, 10);
}

long atol(const char *nptr)
{
    return strtol(nptr, NULL, 10);
}

long long atoll(const char *nptr)
{
    return strtoll(nptr, NULL, 10);
}

double atof(const char *nptr)
{
    return strtod(nptr, NULL);
}

double strtod(const char *nptr, char **endptr)
{
    const char *s = nptr;
    const char *start;
    double v = 0.0;
    double scale = 0.1;
    int neg = 0;
    int any = 0;

    if (s == NULL)
        s = "";
    start = s;
    while (*s == ' ' || *s == '\t' || *s == '\n' || *s == '\r' ||
           *s == '\v' || *s == '\f')
        s++;
    if (*s == '+' || *s == '-')
    {
        neg = (*s == '-');
        s++;
    }
    while (*s >= '0' && *s <= '9')
    {
        v = v * 10.0 + (double)(*s - '0');
        s++;
        any = 1;
    }
    if (*s == '.')
    {
        s++;
        while (*s >= '0' && *s <= '9')
        {
            v += (double)(*s - '0') * scale;
            scale *= 0.1;
            s++;
            any = 1;
        }
    }
    if (!any)
    {
        if (endptr != NULL)
            *endptr = (char *)nptr;
        return 0.0;
    }
    if (*s == 'e' || *s == 'E')
    {
        const char *ep = s + 1;
        int eneg = 0;
        int exp = 0;
        int edigits = 0;

        if (*ep == '+' || *ep == '-')
        {
            eneg = (*ep == '-');
            ep++;
        }
        while (*ep >= '0' && *ep <= '9')
        {
            if (exp < 10000)
                exp = exp * 10 + (*ep - '0');
            ep++;
            edigits = 1;
        }
        if (edigits)
        {
            s = ep;
            while (exp-- > 0)
                v = eneg ? v / 10.0 : v * 10.0;
        }
    }
    if (endptr != NULL)
        *endptr = (char *)s;
    return neg ? -v : v;
}

float strtof(const char *nptr, char **endptr)
{
    return (float)strtod(nptr, endptr);
}

long double strtold(const char *nptr, char **endptr)
{
    return (long double)strtod(nptr, endptr);
}

char *realpath(const char *path, char *resolved_path)
{
    unsigned long n;
    char *out;

    if (path == NULL)
    {
        errno = EINVAL;
        return NULL;
    }
    n = strlen(path) + 1;
    out = resolved_path;
    if (out == NULL)
    {
        out = (char *)malloc(n);
        if (out == NULL)
            return NULL;
    }
    memcpy(out, path, n);
    return out;
}

int abs(int j)
{
    return j < 0 ? -j : j;
}

long labs(long j)
{
    return j < 0 ? -j : j;
}

long long llabs(long long j)
{
    return j < 0 ? -j : j;
}

intmax_t imaxabs(intmax_t j)
{
    return j < 0 ? -j : j;
}

div_t div(int numer, int denom)
{
    div_t r;

    r.quot = numer / denom;
    r.rem = numer % denom;
    return r;
}

ldiv_t ldiv(long numer, long denom)
{
    ldiv_t r;

    r.quot = numer / denom;
    r.rem = numer % denom;
    return r;
}

lldiv_t lldiv(long long numer, long long denom)
{
    lldiv_t r;

    r.quot = numer / denom;
    r.rem = numer % denom;
    return r;
}

static void swap_bytes(unsigned char *a, unsigned char *b, size_t n)
{
    size_t i;

    for (i = 0; i < n; i++)
    {
        unsigned char t = a[i];

        a[i] = b[i];
        b[i] = t;
    }
}

static void qsort_range(unsigned char *base, size_t nmemb, size_t size,
                        int (*cmp)(const void *, const void *))
{
    size_t i, j;
    unsigned char *pivot;

    while (nmemb > 1)
    {
        if (nmemb <= 8)
        {
            for (i = 1; i < nmemb; i++)
            {
                j = i;
                while (j > 0 &&
                       cmp(base + (j - 1) * size, base + j * size) > 0)
                {
                    swap_bytes(base + (j - 1) * size, base + j * size, size);
                    j--;
                }
            }
            return;
        }
        pivot = base + (nmemb / 2) * size;
        swap_bytes(base, pivot, size);
        i = 0;
        for (j = 1; j < nmemb; j++)
        {
            if (cmp(base + j * size, base) < 0)
            {
                i++;
                swap_bytes(base + i * size, base + j * size, size);
            }
        }
        swap_bytes(base, base + i * size, size);
        if (i < nmemb - i - 1)
        {
            qsort_range(base, i, size, cmp);
            base = base + (i + 1) * size;
            nmemb = nmemb - i - 1;
        }
        else
        {
            qsort_range(base + (i + 1) * size, nmemb - i - 1, size, cmp);
            nmemb = i;
        }
    }
}

void qsort(void *base, size_t nmemb, size_t size,
           int (*compar)(const void *, const void *))
{
    if (base == NULL || compar == NULL || nmemb < 2 || size == 0)
        return;
    qsort_range((unsigned char *)base, nmemb, size, compar);
}

void *bsearch(const void *key, const void *base, size_t nmemb, size_t size,
              int (*compar)(const void *, const void *))
{
    const unsigned char *b = (const unsigned char *)base;
    size_t lo = 0;
    size_t hi = nmemb;

    while (lo < hi)
    {
        size_t mid = lo + (hi - lo) / 2;
        int c = compar(key, b + mid * size);

        if (c == 0)
            return (void *)(b + mid * size);
        if (c < 0)
            hi = mid;
        else
            lo = mid + 1;
    }
    return NULL;
}

static unsigned long long g_rand_state = 1;

int rand(void)
{
    g_rand_state = g_rand_state * 6364136223846793005ULL +
                   1442695040888963407ULL;
    return (int)((g_rand_state >> 33) & 0x7fffffffUL);
}

void srand(unsigned int seed)
{
    g_rand_state = seed;
}

void abort(void)
{
    _exit(128 + 6);
}

int system(const char *command)
{
    (void)command;
    errno = ENOSYS;
    return -1;
}

int setenv(const char *name, const char *value, int overwrite)
{
    (void)overwrite;
    if (name == NULL || value == NULL || name[0] == '\0' ||
        strchr(name, '=') != NULL)
    {
        errno = EINVAL;
        return -1;
    }
    /* 当前 libc 没有独立环境块分配器，getenv 可读 crt0 传入的 environ */
    (void)value;
    errno = ENOSYS;
    return -1;
}

int unsetenv(const char *name)
{
    (void)name;
    errno = ENOSYS;
    return -1;
}

int putenv(char *string)
{
    (void)string;
    errno = ENOSYS;
    return -1;
}
