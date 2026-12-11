#include <kernel/memory/heap.h>
#include <kernel/memory/pmm.h>
#include <kernel/serial.h>
#include <kernel/spinlock.h>
#include <stdint.h>

#define HEAP_MAGIC 0x48454150u
#define HEAP_ALIGN 16u
#define HEAP_INIT_PAGES 4u

#define HEAP_MIN_TOTAL (sizeof(heap_block_t) + HEAP_ALIGN)

typedef struct heap_block
{
    size_t size; /* 整块大小 */
    uint32_t magic;
    uint32_t used; /* 空闲标志 */
    struct heap_block *next_free;
    uint64_t _pad;
} heap_block_t;

static heap_block_t *free_head;

/* 空闲链表是全局单例：多核下 kmalloc/kfree 必须整体串行，否则两核会
 * 把同一块空闲块同时翻出来（锁只包链表操作，块内数据不归它管） */
static spinlock_t g_heap_lock = SPINLOCK_INIT;

static size_t align_up(size_t value, size_t align)
{
    return (value + align - 1u) & ~(align - 1u);
}

static heap_block_t *payload_to_block(void *ptr)
{
    return ((heap_block_t *)ptr) - 1;
}

static int block_valid(heap_block_t *block)
{
    if (block == NULL)
        return 0;
    if (block->magic != HEAP_MAGIC)
        return 0;
    if (block->size < HEAP_MIN_TOTAL)
        return 0;
    return 1;
}

static void *block_payload(heap_block_t *block)
{
    return (void *)(block + 1);
}

static void freelist_insert(heap_block_t *block)
{
    heap_block_t *prev = NULL;
    heap_block_t *cur = free_head;

    block->used = 0;
    block->next_free = NULL;

    while (cur != NULL && cur < block)
    {
        prev = cur;
        cur = cur->next_free;
    }

    if (prev == NULL)
        free_head = block;
    else
        prev->next_free = block;
    block->next_free = cur;

    if (cur != NULL &&
        (uint8_t *)block + block->size == (uint8_t *)cur)
    {
        block->size += cur->size;
        block->next_free = cur->next_free;
        cur->magic = 0;
    }

    if (prev != NULL &&
        (uint8_t *)prev + prev->size == (uint8_t *)block)
    {
        prev->size += block->size;
        prev->next_free = block->next_free;
        block->magic = 0;
    }
}

static heap_block_t *heap_add_page()
{
    void *page;
    heap_block_t *block;

    page = (void *)alloc_page();
    if (page == NULL)
        return NULL;

    block = (heap_block_t *)page;
    block->size = (size_t)PAGE_SIZE;
    block->magic = HEAP_MAGIC;
    block->used = 0;
    block->next_free = NULL;
    block->_pad = 0;

    freelist_insert(block);
    return block;
}

static heap_block_t *freelist_find_fit(size_t need_total)
{
    heap_block_t *cur = free_head;

    while (cur != NULL)
    {
        if (!cur->used && cur->size >= need_total)
            return cur;
        cur = cur->next_free;
    }

    return NULL;
}

static void freelist_remove(heap_block_t *block)
{
    heap_block_t *prev = NULL;
    heap_block_t *cur = free_head;

    while (cur != NULL && cur != block)
    {
        prev = cur;
        cur = cur->next_free;
    }

    if (cur == NULL)
        return;

    if (prev == NULL)
        free_head = block->next_free;
    else
        prev->next_free = block->next_free;

    block->next_free = NULL;
}

static int heap_expand(size_t need_total)
{
    size_t pages;
    uint64_t base;
    heap_block_t *block;

    pages = (need_total + (size_t)PAGE_SIZE - 1u) / (size_t)PAGE_SIZE;
    if (pages == 0)
        pages = 1;

    /* 必须一次拿一段连续页：逐个 alloc_page 在并发/碎片化之后拿到的页
     * 未必相邻，无法合并成一个大空闲块，结果就是“物理内存充足但
     * kmalloc(4096) 失败”。 */
    base = alloc_pages((uint64_t)pages);
    if (base == PMM_INVALID_ADDR)
        return -1;

    block = (heap_block_t *)(uintptr_t)base;
    block->size = pages * (size_t)PAGE_SIZE;
    block->magic = HEAP_MAGIC;
    block->used = 0;
    block->next_free = NULL;
    block->_pad = 0;

    freelist_insert(block);
    return 0;
}

static heap_block_t *block_split(heap_block_t *block, size_t need_total)
{
    size_t remain;
    heap_block_t *rest;

    if (block->size < need_total + HEAP_MIN_TOTAL)
        return block;

    remain = block->size - need_total;
    block->size = need_total;

    rest = (heap_block_t *)((uint8_t *)block + need_total);
    rest->size = remain;
    rest->magic = HEAP_MAGIC;
    rest->used = 0;
    rest->next_free = NULL;
    rest->_pad = 0;

    freelist_insert(rest);
    return block;
}

void init_heap()
{
    uint32_t i;

    free_head = NULL;

    for (i = 0; i < HEAP_INIT_PAGES; i++)
    {
        if (heap_add_page() == NULL)
        {
            log_failure("HEAP", "init failed: alloc_page\n");
            return;
        }
    }

    log_success("HEAP", "ready pages=%u hdr=%u\n",
                HEAP_INIT_PAGES, (uint32_t)sizeof(heap_block_t));
}

void *kmalloc(size_t size)
{
    size_t need_total;
    heap_block_t *block;
    uint64_t flags;
    void *ret = NULL;

    if (size == 0)
        return NULL;

    need_total = align_up(sizeof(heap_block_t) + size, HEAP_ALIGN);
    if (need_total < HEAP_MIN_TOTAL)
        need_total = HEAP_MIN_TOTAL;

    flags = spin_lock_irqsave(&g_heap_lock);
    block = freelist_find_fit(need_total);
    if (block == NULL)
    {
        if (heap_expand(need_total) != 0)
            goto out;
        block = freelist_find_fit(need_total);
        if (block == NULL)
            goto out;
    }

    freelist_remove(block);
    block = block_split(block, need_total);
    block->used = 1;
    block->next_free = NULL;
    ret = block_payload(block);
out:
    spin_unlock_irqrestore(&g_heap_lock, flags);
    if (ret == NULL)
        log_failure("HEAP", "kmalloc %lu failed free_pages=%llu\n",
                    (unsigned long)size,
                    (unsigned long long)pmm_free_pages());
    return ret;
}

void kfree(void *ptr)
{
    heap_block_t *block;
    uint64_t flags;

    if (ptr == NULL)
        return;

    block = payload_to_block(ptr);
    flags = spin_lock_irqsave(&g_heap_lock);
    if (!block_valid(block) || !block->used)
    {
        spin_unlock_irqrestore(&g_heap_lock, flags);
        log_failure("HEAP", "kfree: invalid pointer\n");
        return;
    }

    freelist_insert(block);
    spin_unlock_irqrestore(&g_heap_lock, flags);
}