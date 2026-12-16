#ifndef CSOS_MEMORY_VMM_H
#define CSOS_MEMORY_VMM_H

#include <kernel/memory/pmm.h>

#define PTE_PRESENT (1ULL << 0)
#define PTE_WRITABLE (1ULL << 1)
#define PTE_USER (1ULL << 2)
#define PTE_WRITE_THROUGH (1ULL << 3)
#define PTE_CACHE_DISABLE (1ULL << 4)
#define PTE_ACCESSED (1ULL << 5)
#define PTE_DIRTY (1ULL << 6)
#define PTE_HUGE (1ULL << 7)
#define PTE_GLOBAL (1ULL << 8)
#define PTE_COW (1ULL << 9)
#define PTE_NX (1ULL << 63)

#define PTE_ADDR_MASK 0x000FFFFFFFFFF000ULL

void init_vmm(boot_info_t *boot);

int map_page(uint64_t vaddr, uint64_t paddr, uint64_t flags);

uint64_t *vmm_master_pml4(void);
uint64_t *vmm_active_pml4(void);
void vmm_switch_active(uint64_t *root);

uint64_t *vmm_new_user_pml4(uint64_t start, uint64_t end);

int vmm_clone_user_range(uint64_t *dst_pml4, uint64_t *src_pml4,
                         uint64_t start, uint64_t end);

int vmm_handle_cow_fault(uint64_t cr2, uint64_t err);

int vmm_handle_demand_fault(uint64_t cr2, uint64_t err);

/* 用户栈向下扩展缺页处理：满足 [USER_STACK_LIMIT, USER_STACK_TOP) 内未驻留页 */
int vmm_handle_stack_fault(uint64_t cr2, uint64_t err);

int vmm_user_page_ok(uint64_t vaddr, int for_write);

/* 地址是否属于允许用户访问的虚拟区间（映像/栈/堆或 mmap 区） */
int vmm_user_addr_valid(uint64_t vaddr);

void vmm_flush_tlb_all(void);

/* mmap/munmap 支持：映射匿名零页、解除映射、fork 时 COW 克隆 */
int vmm_map_user_anon(uint64_t *pml4, uint64_t start, uint64_t length,
                      int writable);
void vmm_unmap_user_mapping(uint64_t *pml4, uint64_t start, uint64_t length);
int vmm_clone_user_mapping(uint64_t *dst_pml4, uint64_t *src_pml4,
                           uint64_t start, uint64_t length);

void vmm_free_user_pml4(uint64_t *pml4, uint64_t start, uint64_t end);

void vmm_clear_user_high(uint64_t *pml4);

void unmap_user_range(uint64_t start, uint64_t end);

void vmm_framebuffer_info(uint64_t *base_out, uint64_t *size_out,
                          uint32_t *width_out, uint32_t *height_out,
                          uint32_t *pitch_out, uint32_t *phys_w_mm_out,
                          uint32_t *phys_h_mm_out);

int vmm_framebuffer_resize(uint64_t base, uint32_t w, uint32_t h);

int vmm_framebuffer_update(boot_info_t *boot);

uint64_t read_cr2();
uint64_t read_cr3();

#endif
