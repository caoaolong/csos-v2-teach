#ifndef CSOS_TIMEZONE_H
#define CSOS_TIMEZONE_H

#ifdef __cplusplus
extern "C" {
#endif

/* 时区偏移（相对 UTC 的分钟数，东区为正） */
#define CSOS_TZ_MIN_MINUTES (-12 * 60)
#define CSOS_TZ_MAX_MINUTES (14 * 60)
#define CSOS_TZ_DEFAULT_MINUTES (8 * 60)

/* 读取 /etc/system.cfg 的 timezone 配置；缺失或非法时返回默认时区 */
int csos_timezone_load(void);

/* 解析 "+8"、"-5"、"+5:30"、"UTC+08:00" 等格式；成功返回 0 并写出分钟数 */
int csos_timezone_parse(const char *s, int *out_minutes);

/* 格式化为 "+08:00" 形式 */
void csos_timezone_format(int minutes, char *out, unsigned long cap);

#ifdef __cplusplus
}
#endif

#endif