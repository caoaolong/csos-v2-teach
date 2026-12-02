#ifndef CSOS_KERNEL_H
#define CSOS_KERNEL_H

#include <stdint.h>
#include <stddef.h>
#include <stdarg.h>

#define KERNEL_CODE_SEG (1 * 8)
#define KERNEL_DATA_SEG (2 * 8)
#define USER32_CS_SEG (3 * 8 | 3)
#define USER_DATA_SEG (4 * 8 | 3)
#define USER_CODE_SEG (5 * 8 | 3)
#define TSS_SEG (6 * 8)

static inline uint8_t inb(uint16_t port)
{
    uint8_t rv;
    __asm__ volatile("inb %[p], %[v]" : [v] "=a"(rv) : [p] "d"(port));
    return rv;
}

static inline uint16_t inw(uint16_t port)
{
    uint16_t rv;
    __asm__ volatile("in %1, %0" : "=a"(rv) : "dN"(port));
    return rv;
}

static inline void outb(uint16_t port, uint8_t data)
{
    __asm__ volatile("outb %[v], %[p]" : : [p] "d"(port), [v] "a"(data));
}

static inline uint32_t inl(uint16_t port)
{
    uint32_t rv;
    __asm__ volatile("inl %[p], %[v]" : [v] "=a"(rv) : [p] "d"(port));
    return rv;
}

static inline void outl(uint16_t port, uint32_t data)
{
    __asm__ volatile("outl %[v], %[p]" : : [p] "d"(port), [v] "a"(data));
}

static inline void outw(uint16_t port, uint16_t data)
{
    __asm__ volatile("outw %[v], %[p]" : : [p] "d"(port), [v] "a"(data));
}

int vsprintf(char *buf, const char *fmt, va_list args);

#endif