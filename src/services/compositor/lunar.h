#ifndef CSOS_COMP_LUNAR_H
#define CSOS_COMP_LUNAR_H

typedef struct cs_lunar_date
{
    int year;
    int month;
    int day;
    int leap;
} cs_lunar_date_t;

/* 公历日期与 1970-01-01 起的天数互转 */
long cs_days_from_civil(int year, int month, int day);
void cs_civil_from_days(long days, int *year, int *month, int *day);

/* 周一为 0、周日为 6 */
int cs_weekday_mon0(long days);

/* 1900..2100 农历换算；范围外返回 -1 */
int cs_lunar_from_solar(int year, int month, int day,
                        cs_lunar_date_t *out);

const char *cs_lunar_month_name(int month);
const char *cs_lunar_day_name(int day);

/* 返回该公历日期对应的节气名（无则 NULL），覆盖 1900..2100 */
const char *cs_solar_term_name(int year, int month, int day);

#endif
