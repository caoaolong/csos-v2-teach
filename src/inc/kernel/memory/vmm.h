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

/* 处理一次缺页：若是 COW 页写访问则就地解决（独占恢复可写 / 共享复制一页）。
 * 已处理返回 0；与 COW 无关返回 -1（调用方走原有异常路径）。 */
int vmm_handle_cow_fault(uint64_t cr2, uint64_t err);

/* 全量刷 TLB（fork 把父页降级为 COW 只读后，父进程恢复运行前调用） */
void vmm_flush_tlb_all(void);

/* 释放任务私有子树：USER 叶子归还物理页，页表页全部回收（共享表不动）。 */
void vmm_free_user_pml4(uint64_t *pml4, uint64_t start, uint64_t end);

/* 拆除区间内 4K 用户页映射并归还物理页。 */
/* 仅处理置位 PTE_USER 的表项。 */
void unmap_user_range(uint64_t start, uint64_t end);

/* 显存描述（无显存时全 0），供 fb0 设备与 fbmap 用；任一指针可传 NULL 跳过 */
void vmm_framebuffer_info(uint64_t *base_out, uint64_t *size_out,
                          uint32_t *width_out, uint32_t *height_out,
                          uint32_t *pitch_out, uint32_t *phys_w_mm_out,
                          uint32_t *phys_h_mm_out);

/* 运行时改分辨率：重定显存描述并补映射；幂等 */
int vmm_framebuffer_resize(uint64_t base, uint32_t w, uint32_t h);

/* 显存后端改写 boot_info 后重缓存重映射；幂等 */
int vmm_framebuffer_update(boot_info_t *boot);

uint64_t read_cr2();
uint64_t read_cr3();

#endif
