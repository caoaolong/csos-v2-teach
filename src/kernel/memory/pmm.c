#include <kernel/memory/pmm.h>
#include <kernel/memory/pmm_allocator.h>
#include <kernel/serial.h>
#include <kernel/string.h>

/* 页引用计数表（COW 共享用）：每物理帧一个计数，init_pmm 末尾建表。
 * 表本身占的页在建表前分配，故其计数保持 0、永不归还。 */
static uint32_t *g_page_refs;
static uint64_t g_refs_frames;

static void refs_set(uint64_t phys, uint64_t n, uint32_t v)
{
    uint64_t f, i;

    if (g_page_refs == NULL)
        return;
    f = phys / PAGE_SIZE;
    for (i = 0; i < n && f + i < g_refs_frames; i++)
        g_page_refs[f + i] = v;
}

void pmm_ref_inc(uint64_t phys)
{
    uint64_t f = phys / PAGE_SIZE;

    if (g_page_refs == NULL || f >= g_refs_frames)
        return;
    g_page_refs[f]++;
}

uint32_t pmm_ref_count(uint64_t phys)
{
    uint64_t f = phys / PAGE_SIZE;

    if (g_page_refs == NULL || f >= g_refs_frames)
        return 0;
    return g_page_refs[f];
}

void pmm_put_page(uint64_t phys)
{
    uint64_t f = phys / PAGE_SIZE;

    if (g_page_refs == NULL)
    {
        free_page(phys);
        return;
    }
    if (f >= g_refs_frames)
        return; /* 设备映射等管理范围外的帧：从不归还 */
    if (g_page_refs[f] > 1)
        g_page_refs[f]--;
    else if (g_page_refs[f] == 1)
    {
        g_page_refs[f] = 0;
        free_page(phys);
    }
    else
        free_page(phys); /* 未计数的早期帧：维持原有直接归还语义 */
}

extern uint8_t __bootstrap_start[];
extern uint8_t __kernel_phys_end[];

#define PMM_MAX_PHYS (512ULL * 1024 * 1024)

static inline uint64_t page_align_up(uint64_t addr)
{
    return (addr + PAGE_SIZE - 1) & ~(PAGE_SIZE - 1);
}

static inline uint64_t page_align_down(uint64_t addr)
{
    return addr & ~(PAGE_SIZE - 1);
}

static int region_is_usable(uint32_t type)
{
    switch (type)
    {
    case EfiConventionalMemory:
    case EfiBootServicesCode:
    case EfiBootServicesData:
        return 1;
    default:
        return 0;
    }
}

void init_pmm(boot_info_t *boot)
{
    const pmm_allocator_ops_t *alloc;
    uint8_t *ptr;
    uint8_t *end;
    uint64_t max_end = 0;
    uint64_t kernel_start;
    uint64_t kernel_end;
    uint64_t managed_pages;

    if (boot == NULL || boot->magic != CSOS_BOOT_INFO_MAGIC ||
        boot->descriptor_size == 0)
    {
        log_failure("PMM", "init failed: bad boot_info\n");
        return;
    }

    alloc = pmm_allocator_current();

    if (alloc == NULL || alloc->init == NULL || alloc->mark_used == NULL || alloc->mark_free == NULL)
    {
        log_failure("PMM", "init failed: no allocator\n");
        return;
    }

    ptr = (uint8_t *)(uintptr_t)boot->memory_map;
    end = ptr + boot->memory_map_size;

    while (ptr < end)
    {
        memory_descriptor_t *desc = (memory_descriptor_t *)(void *)ptr;
        uint64_t region_end = desc->physical_start + desc->number_of_pages * PAGE_SIZE;

        if (region_is_usable(desc->type) && region_end > max_end)
            max_end = region_end;

        ptr += boot->descriptor_size;
    }

    if (max_end > PMM_MAX_PHYS)
        max_end = PMM_MAX_PHYS;

    managed_pages = max_end / PAGE_SIZE;
    if (alloc->init(managed_pages) != 0)
    {
        log_failure("PMM", "init failed: allocator %s\n", alloc->name);
        return;
    }

    ptr = (uint8_t *)(uintptr_t)boot->memory_map;
    while (ptr < end)
    {
        memory_descriptor_t *desc = (memory_descriptor_t *)(void *)ptr;
        uint64_t start = desc->physical_start;
        uint64_t region_end = start + desc->number_of_pages * PAGE_SIZE;

        if (region_is_usable(desc->type))
            alloc->mark_free(start, region_end);

        ptr += boot->descriptor_size;
    }

    alloc->mark_used(0, PAGE_SIZE);

    kernel_start = page_align_down((uint64_t)(uintptr_t)__bootstrap_start);
    kernel_end = page_align_up((uint64_t)(uintptr_t)__kernel_phys_end);
    alloc->mark_used(kernel_start, kernel_end);

    alloc->mark_used(CSOS_BOOT_INFO_ADDR, CSOS_BOOT_INFO_ADDR + PAGE_SIZE);

    alloc->mark_used(boot->memory_map, boot->memory_map + boot->memory_map_size);

    /* 建页引用计数表：managed_pages 个 uint32_t，从已就绪的分配器里取页 */
    {
        uint64_t bytes = managed_pages * sizeof(uint32_t);
        uint64_t need = (bytes + PAGE_SIZE - 1) / PAGE_SIZE;
        uint64_t mem = alloc_pages(need);

        if (mem != PMM_INVALID_ADDR)
        {
            g_page_refs = (uint32_t *)(uintptr_t)mem;
            g_refs_frames = managed_pages;
            kernel_memset(g_page_refs, 0, (uint32_t)bytes);
        }
        else
            log_failure("PMM", "refcount table alloc failed, COW disabled\n");
    }

    log_success("PMM", "allocator=%s managed pages=%llu free pages=%llu kernel=0x%llx-0x%llx\n",
                alloc->name, alloc->total_pages(), alloc->free_pages(), kernel_start, kernel_end);
}

uint64_t alloc_page()
{
    const pmm_allocator_ops_t *alloc = pmm_allocator_current();
    uint64_t r;

    if (alloc == NULL || alloc->alloc_page == NULL)
        return PMM_INVALID_ADDR;

    r = alloc->alloc_page();
    if (r != PMM_INVALID_ADDR)
        refs_set(r, 1, 1);
    return r;
}

void free_page(uint64_t page)
{
    const pmm_allocator_ops_t *alloc = pmm_allocator_current();

    if (alloc == NULL || alloc->free_page == NULL)
        return;

    alloc->free_page(page);
}

uint64_t alloc_pages(uint64_t n)
{
    const pmm_allocator_ops_t *alloc = pmm_allocator_current();
    uint64_t r;

    if (alloc == NULL || alloc->alloc_pages == NULL || n == 0)
        return PMM_INVALID_ADDR;

    r = alloc->alloc_pages(n);
    if (r != PMM_INVALID_ADDR)
        refs_set(r, n, 1);
    return r;
}

void free_pages(uint64_t page, uint64_t n)
{
    const pmm_allocator_ops_t *alloc = pmm_allocator_current();

    if (alloc == NULL || alloc->free_range == NULL || n == 0)
        return;

    alloc->free_range(page, n);
}

uint64_t pmm_total_pages()
{
    const pmm_allocator_ops_t *alloc = pmm_allocator_current();

    if (alloc == NULL || alloc->total_pages == NULL)
        return 0;

    return alloc->total_pages();
}

uint64_t pmm_free_pages()
{
    const pmm_allocator_ops_t *alloc = pmm_allocator_current();

    if (alloc == NULL || alloc->free_pages == NULL)
        return 0;

    return alloc->free_pages();
}