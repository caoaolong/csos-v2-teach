#include <kernel/kernel_layout.h>
#include <kernel/memory/vmm.h>
#include <kernel/apic.h>
#include <kernel/serial.h>
#include <kernel/string.h>

#define ENTRIES_PER_TABLE 512

static uint64_t *kernel_pml4;

#define VMM_CPU_SLOTS 256
static uint64_t *g_active_pml4[VMM_CPU_SLOTS];

uint64_t *vmm_master_pml4(void);
uint64_t *vmm_active_pml4(void);
void vmm_switch_active(uint64_t *root);
int map_page_in(uint64_t *pml4, uint64_t vaddr, uint64_t paddr, uint64_t flags);

static inline uint64_t pte_addr(uint64_t entry)
{
    return entry & PTE_ADDR_MASK;
}

static void flush_tlb_all()
{
    uint64_t cr3;
    __asm__ volatile("mov %%cr3, %0" : "=r"(cr3));
    __asm__ volatile("mov %0, %%cr3" : : "r"(cr3) : "memory");
}

static void invlpg(uint64_t vaddr)
{
    __asm__ volatile("invlpg (%0)" : : "r"(vaddr) : "memory");
}

static void load_cr3(uint64_t pml4_phys)
{
    __asm__ volatile("mov %0, %%cr3" : : "r"(pml4_phys) : "memory");
}

static int map_kernel_image()
{
    uint64_t phys = kernel_phys_start();
    uint64_t virt = kernel_virt_start();
    uint64_t end = kernel_phys_end();

    while (phys < end)
    {
        if (map_page(virt, phys, PTE_PRESENT | PTE_WRITABLE) != 0)
            return -1;
        phys += PAGE_SIZE;
        virt += PAGE_SIZE;
    }
    return 0;
}

uint64_t read_cr2()
{
    uint64_t value;
    __asm__ volatile("mov %%cr2, %0" : "=r"(value));
    return value;
}

uint64_t read_cr3()
{
    uint64_t value;
    __asm__ volatile("mov %%cr3, %0" : "=r"(value));
    return value;
}

static uint64_t *table_from_entry(uint64_t entry)
{
    if (!(entry & PTE_PRESENT))
        return NULL;
    /* 恒等映射下直接转指针 */
    return (uint64_t *)(uintptr_t)pte_addr(entry);
}

static uint64_t *get_or_alloc_table(uint64_t *parent, uint64_t index)
{
    void *page;

    if (parent[index] & PTE_PRESENT)
    {
        /* 大页不可细分 */
        if (parent[index] & PTE_HUGE)
            return NULL;
        return table_from_entry(parent[index]);
    }

    page = (void *)alloc_page();
    if (page == NULL)
        return NULL;

    kernel_memset(page, 0, (uint32_t)PAGE_SIZE);
    parent[index] = ((uint64_t)(uintptr_t)page) | PTE_PRESENT | PTE_WRITABLE;
    return (uint64_t *)page;
}

/* 显存描述，供设备与映射查询 */
static uint64_t g_fb_base;
static uint64_t g_fb_size;
static uint32_t g_fb_width;
static uint32_t g_fb_height;
static uint32_t g_fb_pitch;
static uint32_t g_fb_phys_w_mm;
static uint32_t g_fb_phys_h_mm;

static int map_framebuffer(boot_info_t *boot)
{
    uint64_t base;
    uint64_t size;
    uint64_t pa;
    uint64_t end;

    if (boot == NULL || boot->framebuffer_base == 0 ||
        boot->framebuffer_width == 0 || boot->framebuffer_height == 0)
    {
        return 0;
    }

    base = boot->framebuffer_base & ~(PAGE_SIZE - 1);
    size = (uint64_t)boot->framebuffer_pixels_per_scanline *
           (uint64_t)boot->framebuffer_height * 4ULL;
    end = (boot->framebuffer_base + size + PAGE_SIZE - 1) & ~(PAGE_SIZE - 1);

    g_fb_base = boot->framebuffer_base;
    g_fb_size = size;
    g_fb_width = boot->framebuffer_width;
    g_fb_height = boot->framebuffer_height;
    g_fb_pitch = boot->framebuffer_pixels_per_scanline * 4u;
    g_fb_phys_w_mm = boot->framebuffer_phys_w_mm;
    g_fb_phys_h_mm = boot->framebuffer_phys_h_mm;

    for (pa = base; pa < end; pa += PAGE_SIZE)
    {
        if (map_page(pa, pa, PTE_PRESENT | PTE_WRITABLE | PTE_WRITE_THROUGH) != 0)
        {
            log_failure("VMM", "map framebuffer failed at 0x%llx\n", pa);
            return -1;
        }
    }

    log_success("VMM", "framebuffer 0x%llx size=0x%llx (%ux%u)\n",
                boot->framebuffer_base, size,
                boot->framebuffer_width, boot->framebuffer_height);
    return 0;
}

/* 运行时改分辨率：重定显存描述并补映射（只增不减，幂等）。
 * base 须与开机同一 LFB；pitch 按 w*4。compositor 重读 /dev/fb0 即跟上。 */
int vmm_framebuffer_resize(uint64_t base, uint32_t w, uint32_t h)
{
    uint64_t size;
    uint64_t pa;
    uint64_t end;

    if (base == 0 || w == 0 || h == 0)
        return -1;
    size = (uint64_t)w * (uint64_t)h * 4ULL;
    end = (base + size + PAGE_SIZE - 1) & ~(PAGE_SIZE - 1);
    for (pa = base & ~(PAGE_SIZE - 1); pa < end; pa += PAGE_SIZE)
    {
        if (map_page(pa, pa, PTE_PRESENT | PTE_WRITABLE | PTE_WRITE_THROUGH) != 0)
        {
            log_failure("VMM", "remap framebuffer failed at 0x%llx\n", pa);
            return -1;
        }
    }
    g_fb_base = base;
    g_fb_size = size;
    g_fb_width = w;
    g_fb_height = h;
    g_fb_pitch = w * 4u;
    log_success("VMM", "framebuffer resized 0x%llx (%ux%u)\n", base, w, h);
    return 0;
}

void vmm_framebuffer_info(uint64_t *base_out, uint64_t *size_out,
                          uint32_t *width_out, uint32_t *height_out,
                          uint32_t *pitch_out, uint32_t *phys_w_mm_out,
                          uint32_t *phys_h_mm_out)
{
    if (base_out != NULL)
        *base_out = g_fb_base;
    if (size_out != NULL)
        *size_out = g_fb_size;
    if (width_out != NULL)
        *width_out = g_fb_width;
    if (height_out != NULL)
        *height_out = g_fb_height;
    if (pitch_out != NULL)
        *pitch_out = g_fb_pitch;
    if (phys_w_mm_out != NULL)
        *phys_w_mm_out = g_fb_phys_w_mm;
    if (phys_h_mm_out != NULL)
        *phys_h_mm_out = g_fb_phys_h_mm;
}

/* boot_info 的显存描述被后端改写后重缓存重映射（virtio-gpu 的
 * pmode 跟随在 init_vmm 之后才定下最终后备缓冲）。幂等。 */
int vmm_framebuffer_update(boot_info_t *boot)
{
    return map_framebuffer(boot);
}

int map_page_in(uint64_t *pml4, uint64_t vaddr, uint64_t paddr, uint64_t flags)
{
    uint64_t *pdpt;
    uint64_t *pd;
    uint64_t *pt;
    uint64_t i4 = (vaddr >> 39) & 0x1FF;
    uint64_t i3 = (vaddr >> 30) & 0x1FF;
    uint64_t i2 = (vaddr >> 21) & 0x1FF;
    uint64_t i1 = (vaddr >> 12) & 0x1FF;

    if (pml4 == NULL)
        return -1;
    if ((vaddr | paddr) & (PAGE_SIZE - 1))
        return -1;

    flags |= PTE_PRESENT;
    flags &= ~PTE_HUGE;

    pdpt = get_or_alloc_table(pml4, i4);
    if (pdpt == NULL)
        return -1;

    pd = get_or_alloc_table(pdpt, i3);
    if (pd == NULL)
        return -1;

    pt = get_or_alloc_table(pd, i2);
    if (pt == NULL)
        return -1;

    if (flags & PTE_USER)
    {
        pml4[i4] |= PTE_USER;
        pdpt[i3] |= PTE_USER;
        pd[i2] |= PTE_USER;
    }

    pt[i1] = (paddr & PTE_ADDR_MASK) | flags;
    invlpg(vaddr);
    return 0;
}

int map_page(uint64_t vaddr, uint64_t paddr, uint64_t flags)
{
    return map_page_in(vmm_active_pml4(), vaddr, paddr, flags);
}

uint64_t *vmm_master_pml4(void)
{
    return kernel_pml4;
}

static unsigned vmm_cpu_slot()
{
    if (!lapic_ready())
        return 0; /* init_lapic 之前只有 BSP 在跑，统一走 0 号槽 */
    return (unsigned)(lapic_id() & 0xFFu);
}

uint64_t *vmm_active_pml4(void)
{
    uint64_t *root = g_active_pml4[vmm_cpu_slot()];

    return root != NULL ? root : kernel_pml4;
}

void vmm_switch_active(uint64_t *root)
{
    unsigned cpu;

    if (root == NULL)
        root = kernel_pml4;
    cpu = vmm_cpu_slot();
    if (root == g_active_pml4[cpu])
        return;
    /* 内核映射相同，切页表安全 */
    load_cr3((uint64_t)(uintptr_t)root);
    g_active_pml4[cpu] = root;
}

/* 拆除用户区间映射并归还物理页 */
void unmap_user_range(uint64_t start, uint64_t end)
{
    uint64_t *root = vmm_active_pml4();
    uint64_t va;

    if (root == NULL)
        return;
    start &= ~(PAGE_SIZE - 1);
    for (va = start; va < end; va += PAGE_SIZE)
    {
        uint64_t pml4e = root[(va >> 39) & 0x1FF];
        uint64_t *pdpt;
        uint64_t pdpte;
        uint64_t *pd;
        uint64_t pde;
        uint64_t *pt;
        uint64_t e;

        if (va + PAGE_SIZE < va)
            break; /* 地址回绕 */
        if (!(pml4e & PTE_PRESENT) || (pml4e & PTE_HUGE))
            continue;
        pdpt = table_from_entry(pml4e);
        if (pdpt == NULL)
            continue;
        pdpte = pdpt[(va >> 30) & 0x1FF];
        if (!(pdpte & PTE_PRESENT) || (pdpte & PTE_HUGE))
            continue;
        pd = table_from_entry(pdpte);
        if (pd == NULL)
            continue;
        pde = pd[(va >> 21) & 0x1FF];
        if (!(pde & PTE_PRESENT) || (pde & PTE_HUGE))
            continue;
        pt = table_from_entry(pde);
        if (pt == NULL)
            continue;
        e = pt[(va >> 12) & 0x1FF];
        if (!(e & PTE_PRESENT) || !(e & PTE_USER) || (e & PTE_HUGE))
            continue;
        if (!(e & PTE_GLOBAL))
            free_page(e & PTE_ADDR_MASK); /* MMIO 页只拆映射不归还 */
        pt[(va >> 12) & 0x1FF] = 0;
        invlpg(va);
    }
}

void init_vmm(boot_info_t *boot)
{
    uint64_t phys_end;
    uint64_t pa;
    void *pml4_page;

    phys_end = pmm_total_pages() * PAGE_SIZE;
    if (phys_end == 0)
    {
        log_failure("VMM", "init failed: PMM not ready\n");
        return;
    }

    /* PML4：长模式下4级分页的最顶层目录 */
    pml4_page = (void *)alloc_page();
    if (pml4_page == NULL)
    {
        log_failure("VMM", "init failed: no page for PML4\n");
        return;
    }

    kernel_memset(pml4_page, 0, (uint32_t)PAGE_SIZE);
    kernel_pml4 = (uint64_t *)pml4_page;

    /* 建表后切换页表 */
    for (pa = 0; pa < phys_end; pa += PAGE_SIZE)
    {
        if (map_page(pa, pa, PTE_PRESENT | PTE_WRITABLE) != 0)
        {
            log_failure("VMM", "identity map failed at 0x%llx\n", pa);
            return;
        }
    }

    if (map_framebuffer(boot) != 0)
        return;

    if (map_kernel_image() != 0)
    {
        log_failure("VMM", "kernel higher-half map failed\n");
        return;
    }

    load_cr3((uint64_t)(uintptr_t)kernel_pml4);
    flush_tlb_all();
    g_active_pml4[0] = kernel_pml4; /* 此刻只有 BSP：置 0 号槽 */

    log_success("VMM", "CR3=0x%llx identity 0x0-0x%llx kernel virt=0x%llx phys=0x%llx-0x%llx\n",
                read_cr3(), phys_end,
                kernel_virt_start(), kernel_phys_start(), kernel_phys_end());
}

/* 用户区须落在单个页表槽内 */
static int user_slot_ok(uint64_t start, uint64_t end, uint64_t *slot_out)
{
    uint64_t s = (start >> 30) & 0x1FF;
    uint64_t e = ((end - 1) >> 30) & 0x1FF;

    if (end <= start || s != e)
        return -1;
    *slot_out = s;
    return 0;
}

uint64_t *vmm_new_user_pml4(uint64_t start, uint64_t end)
{
    uint64_t *pml4;
    uint64_t *pdpt;
    uint64_t *pd;
    uint64_t *master_pdpt;
    uint64_t slot;
    int i;

    if (kernel_pml4 == NULL || user_slot_ok(start, end, &slot) != 0)
        return NULL;
    pml4 = (uint64_t *)alloc_page();
    pdpt = (uint64_t *)alloc_page();
    pd = (uint64_t *)alloc_page();
    if (pml4 == NULL || pdpt == NULL || pd == NULL)
    {
        if (pml4 != NULL)
            free_page((uint64_t)(uintptr_t)pml4);
        if (pdpt != NULL)
            free_page((uint64_t)(uintptr_t)pdpt);
        if (pd != NULL)
            free_page((uint64_t)(uintptr_t)pd);
        return NULL;
    }
    kernel_memset(pml4, 0, (uint32_t)PAGE_SIZE);
    kernel_memset(pd, 0, (uint32_t)PAGE_SIZE);
    for (i = 1; i < 512; i++)
        pml4[i] = kernel_pml4[i];
    if (!(kernel_pml4[0] & PTE_PRESENT))
    {
        free_page((uint64_t)(uintptr_t)pml4);
        free_page((uint64_t)(uintptr_t)pdpt);
        free_page((uint64_t)(uintptr_t)pd);
        return NULL;
    }
    master_pdpt = table_from_entry(kernel_pml4[0]);
    if (master_pdpt == NULL)
    {
        free_page((uint64_t)(uintptr_t)pml4);
        free_page((uint64_t)(uintptr_t)pdpt);
        free_page((uint64_t)(uintptr_t)pd);
        return NULL;
    }
    kernel_memcpy(pdpt, master_pdpt, (uint32_t)PAGE_SIZE);
    if (pdpt[slot] & PTE_PRESENT)
        log_success("VMM", "new_user_pml4: master slot in use, shadowed\n");
    pdpt[slot] = ((uint64_t)(uintptr_t)pd) | PTE_PRESENT | PTE_WRITABLE | PTE_USER;
    pml4[0] = (kernel_pml4[0] & ~PTE_ADDR_MASK) |
              ((uint64_t)(uintptr_t)pdpt & PTE_ADDR_MASK) | PTE_USER;
    return pml4;
}

int vmm_clone_user_range(uint64_t *dst_pml4, uint64_t *src_pml4,
                         uint64_t start, uint64_t end)
{
    uint64_t slot;
    uint64_t *src_pd;
    uint64_t *dst_pd;
    uint64_t *src_pdpt;
    uint64_t *dst_pdpt;
    int pdi;

    if (dst_pml4 == NULL || src_pml4 == NULL ||
        user_slot_ok(start, end, &slot) != 0)
        return -1;
    if (!(dst_pml4[0] & PTE_PRESENT) || !(src_pml4[0] & PTE_PRESENT))
        return -1;
    src_pdpt = table_from_entry(src_pml4[0]);
    dst_pdpt = table_from_entry(dst_pml4[0]);
    if (src_pdpt == NULL || dst_pdpt == NULL)
        return -1;
    if (!(src_pdpt[slot] & PTE_PRESENT))
        return 0; /* 源为空无需拷贝 */
    if (!(dst_pdpt[slot] & PTE_PRESENT) || (dst_pdpt[slot] & PTE_HUGE))
        return -1;
    src_pd = table_from_entry(src_pdpt[slot]);
    dst_pd = table_from_entry(dst_pdpt[slot]);
    if (src_pd == NULL || dst_pd == NULL)
        return -1;

    for (pdi = 0; pdi < 512; pdi++)
    {
        uint64_t se = src_pd[pdi];
        uint64_t *spt;
        uint64_t *dpt;
        int li;

        if (!(se & PTE_PRESENT))
            continue;
        if (se & PTE_HUGE)
            return -1;
        spt = table_from_entry(se);
        if (spt == NULL)
            return -1;
        dpt = (uint64_t *)alloc_page();
        if (dpt == NULL)
            return -1;
        kernel_memset(dpt, 0, (uint32_t)PAGE_SIZE);
        /* 先挂链再拷页 */
        dst_pd[pdi] = ((uint64_t)(uintptr_t)dpt) | PTE_PRESENT | PTE_WRITABLE | PTE_USER;
        for (li = 0; li < 512; li++)
        {
            uint64_t le = spt[li];

            if (!(le & PTE_PRESENT) || (le & PTE_HUGE))
                continue;
            if (le & PTE_GLOBAL)
                continue; /* MMIO 页不克隆 */
            if (!(le & PTE_USER))
            {
                dpt[li] = le; /* 非用户页共享映射 */
                continue;
            }
            {
                void *np = (void *)alloc_page();

                if (np == NULL)
                    return -1;
                kernel_memcpy(np, (void *)(uintptr_t)(le & PTE_ADDR_MASK),
                              (uint32_t)PAGE_SIZE);
                dpt[li] = (le & ~PTE_ADDR_MASK) | ((uint64_t)(uintptr_t)np & PTE_ADDR_MASK);
            }
        }
    }
    return 0;
}

void vmm_free_user_pml4(uint64_t *pml4, uint64_t start, uint64_t end)
{
    uint64_t slot;
    uint64_t *pdpt;
    uint64_t *pd;
    int pdi;

    if (pml4 == NULL)
        return;
    if (user_slot_ok(start, end, &slot) != 0)
    {
        log_failure("VMM", "free_user_pml4: bad range\n");
        return;
    }
    if ((pml4[0] & PTE_PRESENT) != 0)
    {
        pdpt = table_from_entry(pml4[0]);
        if (pdpt != NULL && (pdpt[slot] & PTE_PRESENT) && !(pdpt[slot] & PTE_HUGE))
        {
            pd = table_from_entry(pdpt[slot]);
            if (pd != NULL)
            {
                for (pdi = 0; pdi < 512; pdi++)
                {
                    uint64_t pde = pd[pdi];

                    if (!(pde & PTE_PRESENT) || (pde & PTE_HUGE))
                        continue;
                    {
                        uint64_t *pt = table_from_entry(pde);
                        int li;

                        if (pt == NULL)
                            continue;
                        for (li = 0; li < 512; li++)
                        {
                            uint64_t le = pt[li];

                            if ((le & PTE_PRESENT) && (le & PTE_USER) &&
                                !(le & PTE_HUGE) && !(le & PTE_GLOBAL))
                                free_page(le & PTE_ADDR_MASK); /* MMIO 页不归还 */
                        }
                        free_page((uint64_t)(uintptr_t)pt);
                    }
                    pd[pdi] = 0;
                }
            }
            free_page((uint64_t)(uintptr_t)pd);
        }
        free_page((uint64_t)(uintptr_t)pdpt);
    }
    free_page((uint64_t)(uintptr_t)pml4);
}
