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
#define PTE_COW (1ULL << 9) /* 软件位：写时复制共享页（配合 PMM 引用计数） */
#define PTE_NX (1ULL << 63)

#define PTE_ADDR_MASK 0x000FFFFFFFFFF000ULL

/* 自建 4 级页表，identity map PMM 托管的物理内存，并加载到 CR3 */
void init_vmm(boot_info_t *boot);

/* 建立或拆除 4K 映射。 */
/* 成功返回 0，失败返回 -1。 */
/* unmap 只去掉映射，不释放物理页。 */
int map_page(uint64_t vaddr, uint64_t paddr, uint64_t flags);

uint64_t *vmm_master_pml4(void);
uint64_t *vmm_active_pml4(void);
void vmm_switch_active(uint64_t *root);

uint64_t *vmm_new_user_pml4(uint64_t start, uint64_t end);

/* 把源用户区已映射页克隆到目标：物理页共享（写时复制），不实拷数据。 */
/* 失败返回 -1。 */
int vmm_clone_user_range(uint64_t *dst_pml4, uint64_t *src_pml4,
                         uint64_t start, uint64_t end);

int vmm_handle_cow_fault(uint64_t cr2, uint64_t err);

int vmm_handle_demand_fault(uint64_t cr2, uint64_t err);

/* 查询用户地址所在页是否已映射：1=可安全访问，0=未映射/越界/不可写。
 * for_write 为真时要求页可写（COW 共享页视为可写，写入会先触发一次复制）。
 * 供 copy_*_user 在触碰用户内存前做映射确认——检查与访问之间不存在竞争：
 * 地址空间只属于当前任务，而它此刻正阻塞在本次系统调用里。 */
int vmm_user_page_ok(uint64_t vaddr, int for_write);

void vmm_flush_tlb_all(void);

void vmm_free_user_pml4(uint64_t *pml4, uint64_t start, uint64_t end);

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
