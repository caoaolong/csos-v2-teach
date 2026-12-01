#ifndef CSOS_LIBC_STDIO_H
#define CSOS_LIBC_STDIO_H

#include <stdarg.h>

/* 格式化输出到 stdout：支持 %d %i %u %x %X %o %s %c %% %p */
/* 整数支持 l / ll 修饰；返回输出字符数，失败返回 -1 */
int printf(const char *fmt, ...);
int vprintf(const char *fmt, va_list ap);

/* 规范化日志（与内核 log_success/log_failure 同格式）：
 * [SUCCESS]/[FAILURE] + 全大写模块名 + 消息；SUCCESS 绿、FAILURE 红。
 * 换行由调用方负责。 */
int log_success(const char *mod, const char *fmt, ...);
int log_failure(const char *mod, const char *fmt, ...);

#endif /* CSOS_LIBC_STDIO_H */
