#include "time.h"
#include "sys/time.h"
#include "unistd.h"
#include "abi.h"

static unsigned long long time_ms(void)
{
    long r;

    __asm__ volatile(
        "int $0x80"
        : "=a"(r)
        : "a"((long)SYS_TIME_MS)
        : "memory");
    if (r < 0)
        return 0;
    return (unsigned long long)r;
}

int clock_gettime(clockid_t clk_id, struct timespec *tp)
{
    unsigned long long ms;

    if (tp == NULL)
        return -1;
    (void)clk_id;
    ms = time_ms();
    tp->tv_sec = (time_t)(ms / 1000ULL);
    tp->tv_nsec = (long)((ms % 1000ULL) * 1000000ULL);
    return 0;
}

int clock_getres(clockid_t clk_id, struct timespec *res)
{
    (void)clk_id;
    if (res != NULL)
    {
        res->tv_sec = 0;
        res->tv_nsec = 1000000L;
    }
    return 0;
}

int gettimeofday(struct timeval *tv, struct timezone *tz)
{
    unsigned long long ms;

    if (tv == NULL)
        return -1;
    ms = time_ms();
    tv->tv_sec = (time_t)(ms / 1000ULL);
    tv->tv_usec = (suseconds_t)((ms % 1000ULL) * 1000ULL);
    if (tz != NULL)
    {
        tz->tz_minuteswest = 0;
        tz->tz_dsttime = 0;
    }
    return 0;
}

int settimeofday(const struct timeval *tv, const struct timezone *tz)
{
    (void)tv;
    (void)tz;
    return 0;
}

time_t time(time_t *tloc)
{
    time_t t = (time_t)(time_ms() / 1000ULL);

    if (tloc != NULL)
        *tloc = t;
    return t;
}

clock_t clock(void)
{
    return (clock_t)time_ms() * 1000L;
}

double difftime(time_t time1, time_t time0)
{
    return (double)time1 - (double)time0;
}

static const char g_wday_names[7][4] = {"Sun", "Mon", "Tue", "Wed",
                                        "Thu", "Fri", "Sat"};
static const char g_mon_names[12][4] = {"Jan", "Feb", "Mar", "Apr",
                                        "May", "Jun", "Jul", "Aug",
                                        "Sep", "Oct", "Nov", "Dec"};

static struct tm *break_down(time_t t, struct tm *out)
{
    long days = (long)(t / 86400L);
    long rem = (long)(t % 86400L);
    int z;
    int era;
    unsigned long doe;
    unsigned long yoe;
    unsigned long y;
    unsigned long doy;
    unsigned long mp;

    if (rem < 0)
    {
        rem += 86400L;
        days--;
    }
    /* Civil from days (Howard Hinnant algorithm), epoch 1970-01-01. */
    z = (int)days + 719468;
    era = (z >= 0 ? z : z - 146096) / 146097;
    doe = (unsigned long)(z - era * 146097);
    yoe = (doe - doe / 1460 + doe / 36524 - doe / 146096) / 365;
    y = yoe + (unsigned long)era * 400UL;
    doy = doe - (365UL * yoe + yoe / 4UL - yoe / 100UL);
    mp = (5UL * doy + 2UL) / 153UL;
    out->tm_mday = (int)(doy - (153UL * mp + 2UL) / 5UL + 1UL);
    out->tm_mon = (int)(mp < 10UL ? mp + 2UL : mp - 10UL);
    out->tm_year = (int)(y + (out->tm_mon <= 1 ? 1UL : 0UL)) - 1900;
    out->tm_hour = (int)(rem / 3600L);
    out->tm_min = (int)((rem % 3600L) / 60L);
    out->tm_sec = (int)(rem % 60L);
    out->tm_wday = (int)((days + 4L) % 7L);
    if (out->tm_wday < 0)
        out->tm_wday += 7;
    out->tm_yday = (int)doy;
    out->tm_isdst = 0;
    return out;
}

static struct tm g_tm;

struct tm *gmtime(const time_t *timep)
{
    if (timep == NULL)
        return NULL;
    return break_down(*timep, &g_tm);
}

struct tm *localtime(const time_t *timep)
{
    return gmtime(timep);
}

struct tm *gmtime_r(const time_t *timep, struct tm *result)
{
    if (timep == NULL || result == NULL)
        return NULL;
    return break_down(*timep, result);
}

struct tm *localtime_r(const time_t *timep, struct tm *result)
{
    return gmtime_r(timep, result);
}

time_t mktime(struct tm *tm)
{
    long year;
    long mon;
    long days;
    long y;
    long era;
    long doe;
    long yoe;
    long doy;
    long mp;
    long d;
    long m;

    if (tm == NULL)
        return -1;
    year = (long)tm->tm_year + 1900;
    mon = (long)tm->tm_mon;
    year += mon / 12;
    mon %= 12;
    if (mon < 0)
    {
        mon += 12;
        year--;
    }
    y = year - (mon <= 1 ? 1 : 0);
    era = (y >= 0 ? y : y - 399) / 400;
    yoe = y - era * 400;
    mp = (mon > 1 ? mon - 2 : mon + 10);
    doy = (153 * mp + 2) / 5 + (long)tm->tm_mday - 1;
    doe = yoe * 365 + yoe / 4 - yoe / 100 + doy;
    days = era * 146097 + doe - 719468;
    d = days * 86400L + (long)tm->tm_hour * 3600L +
        (long)tm->tm_min * 60L + (long)tm->tm_sec;
    m = d;
    (void)m;
    return (time_t)d;
}

static void append_num(char *out, size_t cap, size_t *pos, long v, int width)
{
    char tmp[32];
    int n = 0;
    int i;

    if (v < 0)
    {
        if (*pos + 1 < cap)
            out[(*pos)++] = '-';
        v = -v;
    }
    if (v == 0)
        tmp[n++] = '0';
    while (v > 0 && n < (int)sizeof(tmp))
    {
        tmp[n++] = (char)('0' + v % 10);
        v /= 10;
    }
    while (n < width && *pos + 1 < cap)
    {
        out[(*pos)++] = '0';
        width--;
    }
    for (i = n - 1; i >= 0 && *pos + 1 < cap; i--)
        out[(*pos)++] = tmp[i];
}

size_t strftime(char *s, size_t max, const char *format,
                const struct tm *tm)
{
    size_t pos = 0;

    if (s == NULL || format == NULL || tm == NULL || max == 0)
        return 0;
    for (; *format != '\0'; format++)
    {
        const char *str = NULL;

        if (*format != '%')
        {
            if (pos + 1 >= max)
                return 0;
            s[pos++] = *format;
            continue;
        }
        format++;
        switch (*format)
        {
        case 'Y':
            append_num(s, max, &pos, tm->tm_year + 1900, 4);
            break;
        case 'y':
            append_num(s, max, &pos, (tm->tm_year + 1900) % 100, 2);
            break;
        case 'm':
            append_num(s, max, &pos, tm->tm_mon + 1, 2);
            break;
        case 'd':
            append_num(s, max, &pos, tm->tm_mday, 2);
            break;
        case 'H':
            append_num(s, max, &pos, tm->tm_hour, 2);
            break;
        case 'M':
            append_num(s, max, &pos, tm->tm_min, 2);
            break;
        case 'S':
            append_num(s, max, &pos, tm->tm_sec, 2);
            break;
        case 'j':
            append_num(s, max, &pos, tm->tm_yday + 1, 3);
            break;
        case 'a':
            str = g_wday_names[tm->tm_wday % 7];
            break;
        case 'b':
        case 'h':
            str = g_mon_names[tm->tm_mon % 12];
            break;
        case '%':
            str = "%";
            break;
        default:
            str = "";
            break;
        }
        if (str != NULL)
        {
            while (*str != '\0')
            {
                if (pos + 1 >= max)
                    return 0;
                s[pos++] = *str++;
            }
        }
    }
    s[pos] = '\0';
    return pos;
}

char *asctime(const struct tm *tm)
{
    static char buf[32];

    if (tm == NULL)
        return NULL;
    strftime(buf, sizeof(buf), "%a %b %d %H:%M:%S %Y", tm);
    return buf;
}

char *ctime(const time_t *timep)
{
    return asctime(localtime(timep));
}

char *ctime_r(const time_t *timep, char *buf)
{
    struct tm *tm;

    if (buf == NULL || timep == NULL)
        return NULL;
    tm = localtime(timep);
    if (tm == NULL)
        return NULL;
    if (strftime(buf, 32, "%a %b %d %H:%M:%S %Y\n", tm) == 0)
        return NULL;
    return buf;
}

int nanosleep(const struct timespec *req, struct timespec *rem)
{
    if (req == NULL || req->tv_sec < 0 || req->tv_nsec < 0 ||
        req->tv_nsec >= 1000000000L)
        return -1;
    sleep((unsigned long)req->tv_sec * 1000UL +
          (unsigned long)(req->tv_nsec / 1000000L));
    if (rem != NULL)
    {
        rem->tv_sec = 0;
        rem->tv_nsec = 0;
    }
    return 0;
}
