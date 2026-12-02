#ifndef SERIAL_H
#define SERIAL_H

#include <kernel/kernel.h>

#define VGA_ADDR ((volatile uint16_t *)0xB8000)
#define COM1 0x3F8

void serial_init();
void put_string(const char *s);
int fput_string(const char *fmt, ...);

int log_success(const char *mod, const char *fmt, ...);
int log_failure(const char *mod, const char *fmt, ...);

void init_serial_dev();

void serial_write_raw(const void *buf, uint64_t len);

#endif