#include <kernel/memory/pmm.h>
#include <kernel/memory/pmm_allocator.h>
#include <kernel/serial.h>
#include <kernel/smp.h>
#include <kernel/spinlock.h>
#include <kernel/string.h>

/* 页引用计数表（COW 共享用）：每物理帧一个计数，init_pmm 末尾建表。
 * 表本身占的页在建表前分配，故其计数保持 0、永不归还。 */
static uint32_t *g_page_refs;
static uint64_t g_refs_frames;

/* 多核下页分配与引用计数必须成组操作：一把锁护住分配器位图与引用表，
 * 避免两核同时把同一物理页分出去、或计数增减中途被打断 */
static spinlock_t g_pmm_lock = SPINLOCK_INIT;

static void refs_set(uint64_t phys, uint64_t n, uint32_t v)
{
    uint64_t f, i;

    if (g_page_refs == NULL)
        return;
    f = phys / PAGE_SIZE;
    for (i = 0; i < n && f + i < g_refs_frames; i++)
        g_page_refs[f + i] = v;
}

/* 持锁版归还：pmm_put_page 在同一临界区内调，避免重复抢锁 */
static void free_page_locked(uint64_t page)
{
    const pmm_allocator_ops_t *alloc = pmm_allocator_current();

    if (alloc == NULL || alloc->free_page == NULL)
        return;

    alloc->free_page(page);
}

void pmm_ref_inc(uint64_t phys)
{
    uint64_t f = phys / PAGE_SIZE;
    uint64_t flags;

    flags = spin_lock_irqsave(&g_pmm_lock);
    if (g_page_refs != NULL && f < g_refs_frames)
        g_page_refs[f]++;
    spin_unlock_irqrestore(&g_pmm_lock, flags);
}

uint32_t pmm_ref_count(uint64_t phys)
{
    uint64_t f = phys / PAGE_SIZE;
    uint64_t flags;
    uint32_t v = 0;

    flags = spin_lock_irqsave(&g_pmm_lock);
    if (g_page_refs != NULL && f < g_refs_frames)
        v = g_page_refs[f];
    spin_unlock_irqrestore(&g_pmm_lock, flags);
    return v;
}

void pmm_put_page(uint64_t phys)
{
    uint64_t f = phys / PAGE_SIZE;
    uint64_t flags;

    flags = spin_lock_irqsave(&g_pmm_lock);
    if (g_page_refs == NULL)
    {
        free_page_locked(phys);
    }
    else if (f >= g_refs_frames)
    {
        /* 设备映射等管理范围外的帧：从不归还 */
    }
    else if (g_page_refs[f] > 1)
        g_page_refs[f]--;
    else if (g_page_refs[f] == 1)
    {
        g_page_refs[f] = 0;
        free_page_locked(phys);
    }
    else
        free_page_locked(phys); /* 未计数的早期帧：维持原有直接归还语义 */
    spin_unlock_irqrestore(&g_pmm_lock, flags);
}

extern uint8_t __bootstrap_start[];
extern uint8_t __kernel_phys_end[];

/* PMM 管理与恒等映射的覆盖上限：须盖住固件数据（ACPI 表等）可能
 * 出现的整个低地址区，否则内存大于此值时 init_acpi 读表会缺页 */
#define PMM_MAX_PHYS (4ULL * 1024 * 1024 * 1024)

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

    /* 固件交来的映射表三字段先验明再走：任一异常都明确报错停住，
     * 避免顺着坏指针一路读进未映射区最后只剩一条缺页 panic */
    log_success("PMM", "uefi map=0x%llx bytes=%llu desc_size=%llu\n",
                (unsigned long long)boot->memory_map,
                (unsigned long long)boot->memory_map_size,
                (unsigned long long)boot->descriptor_size);
    if (boot->memory_map == 0 || boot->memory_map_size == 0 ||
        boot->memory_map_size > (16ULL << 20) ||
        boot->descriptor_size < sizeof(memory_descriptor_t) ||
        boot->descriptor_size > 256)
    {
        log_failure("PMM", "init failed: bad uefi memory map fields\n");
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

    /* AP 启动跳板页：低内存中的页表页曾在此被分配，AP 启动写入跳板
     * 代码时把该页的页表项覆写掉。整页预留给跳板独占。 */
    alloc->mark_used(SMP_TRAMPOLINE_PHYS, SMP_TRAMPOLINE_PHYS + PAGE_SIZE);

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
    uint64_t flags;

    if (alloc == NULL || alloc->alloc_page == NULL)
        return PMM_INVALID_ADDR;

    flags = spin_lock_irqsave(&g_pmm_lock);
    r = alloc->alloc_page();
    if (r != PMM_INVALID_ADDR)
        refs_set(r, 1, 1);
    spin_unlock_irqrestore(&g_pmm_lock, flags);
    return r;
}

void free_page(uint64_t page)
{
    uint64_t flags;

    flags = spin_lock_irqsave(&g_pmm_lock);
    free_page_locked(page);
    spin_unlock_irqrestore(&g_pmm_lock, flags);
}

uint64_t alloc_pages(uint64_t n)
{
    const pmm_allocator_ops_t *alloc = pmm_allocator_current();
    uint64_t r;
    uint64_t flags;

    if (alloc == NULL || alloc->alloc_pages == NULL || n == 0)
        return PMM_INVALID_ADDR;

    flags = spin_lock_irqsave(&g_pmm_lock);
    r = alloc->alloc_pages(n);
    if (r != PMM_INVALID_ADDR)
        refs_set(r, n, 1);
    spin_unlock_irqrestore(&g_pmm_lock, flags);
    return r;
}

void free_pages(uint64_t page, uint64_t n)
{
    const pmm_allocator_ops_t *alloc = pmm_allocator_current();
    uint64_t flags;

    if (alloc == NULL || alloc->free_range == NULL || n == 0)
        return;

    flags = spin_lock_irqsave(&g_pmm_lock);
    alloc->free_range(page, n);
    spin_unlock_irqrestore(&g_pmm_lock, flags);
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