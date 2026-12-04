#ifndef CSOS_MEMORY_PMM_H
#define CSOS_MEMORY_PMM_H

#include <stdint.h>
#include <stddef.h>

#define PAGE_SIZE 4096ULL

#define PMM_INVALID_ADDR ((uint64_t)-1)

#define CSOS_BOOT_INFO_ADDR 0x40000ULL
#define CSOS_BOOT_INFO_MAGIC 0xC505B007ULL

typedef enum
{
    EfiReservedMemoryType,
    EfiLoaderCode,
    EfiLoaderData,
    EfiBootServicesCode,
    EfiBootServicesData,
    EfiRuntimeServicesCode,
    EfiRuntimeServicesData,
    EfiConventionalMemory,
    EfiUnusableMemory,
    EfiACPIReclaimMemory,
    EfiACPIMemoryNVS,
    EfiMemoryMappedIO,
    EfiMemoryMappedIOPortSpace,
    EfiPalCode,
    EfiPersistentMemory,
    EfiMaxMemoryType,
    MEMORY_TYPE_OEM_RESERVED_MIN = 0x70000000,
    MEMORY_TYPE_OEM_RESERVED_MAX = 0x7FFFFFFF,
    MEMORY_TYPE_OS_RESERVED_MIN = 0x80000000,
    MEMORY_TYPE_OS_RESERVED_MAX = 0xFFFFFFFF
} efi_memory_type;

typedef struct memory_descriptor
{
    uint32_t type;
    uint32_t _pad;
    uint64_t physical_start;
    uint64_t virtual_start;
    uint64_t number_of_pages;
    uint64_t attribute;
} memory_descriptor_t;

typedef struct boot_info
{
    uint64_t magic;

    uint64_t framebuffer_base;
    uint32_t framebuffer_width;
    uint32_t framebuffer_height;
    uint32_t framebuffer_pixels_per_scanline;
    uint32_t framebuffer_pixel_format; /* EFI_GRAPHICS_PIXEL_FORMAT */

    uint64_t memory_map;
    uint64_t memory_map_size;
    uint64_t descriptor_size;
    uint32_t descriptor_version;

    uint64_t rsdp;

    uint64_t config_addr;
    uint64_t config_size;

    /* 显示器物理尺寸（EDID，毫米；0 为未知，按 96DPI 保底）。 */
    /* 缺字段时读到 0 即保底。 */
    uint32_t framebuffer_phys_w_mm;
    uint32_t framebuffer_phys_h_mm;
} boot_info_t;

/* 扫描 Memory Map，建立空闲页 bitmap，标记内核占用页 */
void init_pmm(boot_info_t *boot_info);

/* 分配 / 释放一页；返回物理地址（当前 identity map 下可直接当指针用） */
uint64_t alloc_page();
void free_page(uint64_t addr);

/* 分配或释放 n 个连续物理页。 */
/* 失败返回 PMM_INVALID_ADDR。 */
/* 地址须页对齐。 */
uint64_t alloc_pages(uint64_t n);
void free_pages(uint64_t addr, uint64_t n);

uint64_t pmm_total_pages();
uint64_t pmm_free_pages();

/* 页引用计数（fork 写时复制用）：alloc 出的页计数为 1，
 * pmm_ref_inc 增加一次引用；pmm_put_page 释放一次引用、归零才真正归还。
 * PMM 管理范围之外的物理页（设备映射等）不计数，三个函数对其均为 no-op。 */
void pmm_ref_inc(uint64_t phys);
uint32_t pmm_ref_count(uint64_t phys);
void pmm_put_page(uint64_t phys);

#endif