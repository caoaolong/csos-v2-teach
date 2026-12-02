#ifndef CSOS_LAYOUT_H
#define CSOS_LAYOUT_H

#include <stdint.h>

#define KERNEL_VIRT_BASE 0xFFFFFFFF80000000ULL
#define KERNEL_PHYS_BASE 0x100000ULL

extern char __bootstrap_start[];
extern char __bootstrap_end[];
extern char __kernel_phys_start[];
extern char __kernel_phys_end[];
extern char __kernel_virt_start[];
extern char __kernel_start[];
extern char __kernel_end[];

static inline uint64_t kernel_phys_start()
{
    return (uint64_t)(uintptr_t)__kernel_phys_start;
}

static inline uint64_t kernel_phys_end()
{
    return (uint64_t)(uintptr_t)__kernel_phys_end;
}

static inline uint64_t kernel_virt_start()
{
    return (uint64_t)(uintptr_t)__kernel_virt_start;
}

static inline void *phys_to_virt(uint64_t phys)
{
    return (void *)(uintptr_t)phys;
}

#endif
