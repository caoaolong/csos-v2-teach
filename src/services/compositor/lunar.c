#include "lunar.h"
#include <stdint.h>

#define LUNAR_YEAR_MIN 1900
#define LUNAR_YEAR_MAX 2100

/* 1900..2100 农历年表：低 4 位闰月，0x10000 闰月大小，
 * 0x8000..0x10 依次表示十二个月是否为 30 天。 */
static const uint32_t g_lunar_info[] = {
    0x04bd8, 0x04ae0, 0x0a570, 0x054d5, 0x0d260, 0x0d950, 0x16554, 0x056a0, 0x09ad0, 0x055d2,
    0x04ae0, 0x0a5b6, 0x0a4d0, 0x0d250, 0x1d295, 0x0b550, 0x056a0, 0x0ada2, 0x095b0, 0x14977,
    0x049b0, 0x0a4b0, 0x0b4b5, 0x06a50, 0x06d40, 0x1ab54, 0x02b60, 0x09570, 0x052f2, 0x04970,
    0x06566, 0x0d4a0, 0x0ea50, 0x16a95, 0x05ad0, 0x02b60, 0x186e3, 0x092e0, 0x1c8d7, 0x0c950,
    0x0d4a0, 0x1d8a6, 0x0b550, 0x056a0, 0x1a5b4, 0x025d0, 0x092d0, 0x0d2b2, 0x0a950, 0x0b557,
    0x06ca0, 0x0b550, 0x15355, 0x04da0, 0x0a5b0, 0x14573, 0x052b0, 0x0a9a8, 0x0e950, 0x06aa0,
    0x0aea6, 0x0ab50, 0x04b60, 0x0aae4, 0x0a570, 0x05260, 0x0f263, 0x0d950, 0x05b57, 0x056a0,
    0x096d0, 0x04dd5, 0x04ad0, 0x0a4d0, 0x0d4d4, 0x0d250, 0x0d558, 0x0b540, 0x0b6a0, 0x195a6,
    0x095b0, 0x049b0, 0x0a974, 0x0a4b0, 0x0b27a, 0x06a50, 0x06d40, 0x0af46, 0x0ab60, 0x09570,
    0x04af5, 0x04970, 0x064b0, 0x074a3, 0x0ea50, 0x06b58, 0x05ac0, 0x0ab60, 0x096d5, 0x092e0,
    0x0c960, 0x0d954, 0x0d4a0, 0x0da50, 0x07552, 0x056a0, 0x0abb7, 0x025d0, 0x092d0, 0x0cab5,
    0x0a950, 0x0b4a0, 0x0baa4, 0x0ad50, 0x055d9, 0x04ba0, 0x0a5b0, 0x15176, 0x052b0, 0x0a930,
    0x07954, 0x06aa0, 0x0ad50, 0x05b52, 0x04b60, 0x0a6e6, 0x0a4e0, 0x0d260, 0x0ea65, 0x0d530,
    0x05aa0, 0x076a3, 0x096d0, 0x04afb, 0x04ad0, 0x0a4d0, 0x1d0b6, 0x0d250, 0x0d520, 0x0dd45,
    0x0b5a0, 0x056d0, 0x055b2, 0x049b0, 0x0a577, 0x0a4b0, 0x0aa50, 0x1b255, 0x06d20, 0x0ada0,
    0x14b63, 0x09370, 0x049f8, 0x04970, 0x064b0, 0x168a6, 0x0ea50, 0x06b20, 0x1a6c4, 0x0aae0,
    0x092e0, 0x0d2e3, 0x0c960, 0x0d557, 0x0d4a0, 0x0da50, 0x05d55, 0x056a0, 0x0a6d0, 0x055d4,
    0x052d0, 0x0a9b8, 0x0a950, 0x0b4a0, 0x0b6a6, 0x0ad50, 0x055a0, 0x0aba4, 0x0a5b0, 0x052b0,
    0x0b273, 0x06930, 0x07337, 0x06aa0, 0x0ad50, 0x14b55, 0x04b60, 0x0a570, 0x054e4, 0x0d160,
    0x0e968, 0x0d520, 0x0daa0, 0x16aa6, 0x056d0, 0x04ae0, 0x0a9d4, 0x0a4d0, 0x0d150, 0x0f252,
    0x0d520,
};

static const char *const g_lunar_months[13] = {
    "", "正月", "二月", "三月", "四月", "五月", "六月",
    "七月", "八月", "九月", "十月", "冬月", "腊月",
};

static const char *const g_lunar_days[31] = {
    "",
    "初一", "初二", "初三", "初四", "初五", "初六", "初七", "初八", "初九", "初十",
    "十一", "十二", "十三", "十四", "十五", "十六", "十七", "十八", "十九", "二十",
    "廿一", "廿二", "廿三", "廿四", "廿五", "廿六", "廿七", "廿八", "廿九", "三十",
};

static const char *const g_solar_terms[24] = {
    "小寒", "大寒", "立春", "雨水", "惊蛰", "春分",
    "清明", "谷雨", "立夏", "小满", "芒种", "夏至",
    "小暑", "大暑", "立秋", "处暑", "白露", "秋分",
    "寒露", "霜降", "立冬", "小雪", "大雪", "冬至",
};

/* 1900-01-06 02:05 UTC 到各节气分钟偏移（通用近似公式） */
static const int g_term_minutes[24] = {
    0, 21208, 42467, 63836, 85337, 107014, 128867, 150921,
    173149, 195551, 218072, 240693, 263343, 285989, 308563, 331033,
    353350, 375494, 397447, 419210, 440795, 462224, 483532, 504758,
};

static long floor_div(long a, long b)
{
    long q = a / b;
    long r = a % b;

    if (r < 0)
        q--;
    return q;
}

long cs_days_from_civil(int year, int month, int day)
{
    long y = year - (month <= 2 ? 1 : 0);
    long era = floor_div(y, 400);
    unsigned yoe = (unsigned)(y - era * 400);
    unsigned m = (unsigned)month;
    unsigned mp = m > 2u ? m - 3u : m + 9u;
    unsigned doy = (153u * mp + 2u) / 5u + (unsigned)day - 1u;
    unsigned doe = yoe * 365u + yoe / 4u - yoe / 100u + doy;

    return era * 146097L + (long)doe - 719468L;
}

void cs_civil_from_days(long days, int *year, int *month, int *day)
{
    long z = days + 719468L;
    long era = floor_div(z, 146097L);
    unsigned doe = (unsigned)(z - era * 146097L);
    unsigned yoe = (doe - doe / 1460u + doe / 36524u - doe / 146096u) / 365u;
    long y = (long)yoe + era * 400L;
    unsigned doy = doe - (365u * yoe + yoe / 4u - yoe / 100u);
    unsigned mp = (5u * doy + 2u) / 153u;
    unsigned d = doy - (153u * mp + 2u) / 5u + 1u;
    unsigned m = mp < 10u ? mp + 3u : mp - 9u;

    y += (m <= 2u);
    if (year != 0)
        *year = (int)y;
    if (month != 0)
        *month = (int)m;
    if (day != 0)
        *day = (int)d;
}

int cs_weekday_mon0(long days)
{
    long w = (days + 3L) % 7L;

    if (w < 0)
        w += 7L;
    return (int)w;
}

static int lunar_leap_month(int year)
{
    return (int)(g_lunar_info[year - LUNAR_YEAR_MIN] & 0x0Fu);
}

static int lunar_month_days(int year, int month)
{
    return (g_lunar_info[year - LUNAR_YEAR_MIN] & (0x10000u >> month))
               ? 30
               : 29;
}

static int lunar_leap_days(int year)
{
    if (lunar_leap_month(year) == 0)
        return 0;
    return (g_lunar_info[year - LUNAR_YEAR_MIN] & 0x10000u) ? 30 : 29;
}

static int lunar_year_days(int year)
{
    int sum = 348;
    uint32_t bit;

    for (bit = 0x8000u; bit > 0x8u; bit >>= 1)
    {
        if ((g_lunar_info[year - LUNAR_YEAR_MIN] & bit) != 0)
            sum++;
    }
    return sum + lunar_leap_days(year);
}

int cs_lunar_from_solar(int year, int month, int day, cs_lunar_date_t *out)
{
    long offset;
    int ly;
    int leap;
    int m;

    if (out == 0 || year < LUNAR_YEAR_MIN || year > LUNAR_YEAR_MAX)
        return -1;
    offset = cs_days_from_civil(year, month, day) -
             cs_days_from_civil(1900, 1, 31);
    if (offset < 0)
        return -1;
    ly = LUNAR_YEAR_MIN;
    while (ly <= LUNAR_YEAR_MAX)
    {
        int days = lunar_year_days(ly);

        if (offset < days)
            break;
        offset -= days;
        ly++;
    }
    if (ly > LUNAR_YEAR_MAX)
        return -1;

    leap = lunar_leap_month(ly);
    for (m = 1; m <= 12; m++)
    {
        int days = lunar_month_days(ly, m);

        if (offset < days)
        {
            out->year = ly;
            out->month = m;
            out->day = (int)offset + 1;
            out->leap = 0;
            return 0;
        }
        offset -= days;
        if (leap == m)
        {
            int ld = lunar_leap_days(ly);

            if (offset < ld)
            {
                out->year = ly;
                out->month = m;
                out->day = (int)offset + 1;
                out->leap = 1;
                return 0;
            }
            offset -= ld;
        }
    }
    return -1;
}

const char *cs_lunar_month_name(int month)
{
    if (month < 1 || month > 12)
        return "";
    return g_lunar_months[month];
}

const char *cs_lunar_day_name(int day)
{
    if (day < 1 || day > 30)
        return "";
    return g_lunar_days[day];
}

static long solar_term_days(int year, int index)
{
    int64_t base_ms = (int64_t)cs_days_from_civil(1900, 1, 6) * 86400000LL +
                      (int64_t)(2 * 3600 + 5 * 60) * 1000LL;
    int64_t tenths = (int64_t)315569259747LL * (int64_t)(year - 1900) +
                     (int64_t)g_term_minutes[index] * 600000LL +
                     base_ms * 10LL;

    return (long)floor_div((long)tenths, 864000000L);
}

const char *cs_solar_term_name(int year, int month, int day)
{
    long target = cs_days_from_civil(year, month, day);
    int i;

    if (year < 1900 || year > 2100)
        return 0;
    for (i = 0; i < 24; i++)
    {
        if (solar_term_days(year, i) == target)
            return g_solar_terms[i];
    }
    return 0;
}
