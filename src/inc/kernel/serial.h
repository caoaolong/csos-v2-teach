#ifndef SERIAL_H
#define SERIAL_H

#include <kernel/kernel.h>

#define VGA_ADDR ((volatile uint16_t *)0xB8000)
#define COM1 0x3F8

void serial_init();
void put_string(const char *s);
int fput_string(const char *fmt, ...);

/* 规范化串口日志：[SUCCESS]/[FAILURE] + 大写模块名 + 消息。
 * SUCCESS 绿色、FAILURE 红色（ANSI 转义）；VGA 文本镜像自动过滤
 * 转义序列，只显示纯文本。换行由调用方负责（与 fput_string 一致）。
 * 用法：log_success("MOUSE", "ready IRQ%u vector=%u\n", irq, vec); */
int log_success(const char *mod, const char *fmt, ...);
int log_failure(const char *mod, const char *fmt, ...);

void init_serial_dev();

void serial_write_raw(const void *buf, uint64_t len);

#endif /* SERIAL_H */