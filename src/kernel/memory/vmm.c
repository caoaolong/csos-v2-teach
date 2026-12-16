#include <kernel/kernel_layout.h>
#include <kernel/memory/vmm.h>
#include <kernel/apic.h>
#include <kernel/sched.h>
#include <kernel/serial.h>
#include <kernel/spinlock.h>
#include <kernel/string.h>
#include <kernel/user.h>
#include <kernel/fs/vfs.h>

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

/* x86手册规定执行写CR3寄存器操作就会导致TLB刷新 */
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
    return (uint64_t *)(uintptr_t)pte_addr(entry);
}

static uint64_t *get_or_alloc_table(uint64_t *parent, uint64_t index)
{
    void *page;

    if (parent[index] & PTE_PRESENT)
    {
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

/* 取/建用户页表路径：创建的中间表项带 PTE_USER，避免内核共享表被误标。 */
static uint64_t *ensure_user_table(uint64_t *parent, uint64_t index, int create)
{
    uint64_t e = parent[index];
    uint64_t pa;
    uint64_t *table;

    if (e & PTE_PRESENT)
    {
        if (e & PTE_HUGE)
            return NULL;
        if (create)
            parent[index] |= PTE_USER;
        return table_from_entry(e);
    }
    if (!create)
        return NULL;
    pa = alloc_page();
    if (pa == 0 || pa == PMM_INVALID_ADDR)
        return NULL;
    table = (uint64_t *)(uintptr_t)pa;
    kernel_memset(table, 0, (uint32_t)PAGE_SIZE);
    parent[index] = (pa & PTE_ADDR_MASK) | PTE_PRESENT | PTE_WRITABLE |
                    PTE_USER;
    return table;
}

static uint64_t *vmm_pte_slot(uint64_t *pml4, uint64_t vaddr, int create)
{
    uint64_t *pdpt;
    uint64_t *pd;
    uint64_t *pt;

    if (pml4 == NULL)
        return NULL;
    pdpt = ensure_user_table(pml4, (vaddr >> 39) & 0x1FF, create);
    if (pdpt == NULL)
        return NULL;
    pd = ensure_user_table(pdpt, (vaddr >> 30) & 0x1FF, create);
    if (pd == NULL)
        return NULL;
    pt = ensure_user_table(pd, (vaddr >> 21) & 0x1FF, create);
    if (pt == NULL)
        return NULL;
    return &pt[(vaddr >> 12) & 0x1FF];
}

static void unmap_user_pages_in(uint64_t *pml4, uint64_t start, uint64_t end)
{
    uint64_t va;

    if (pml4 == NULL)
        return;
    start &= ~(PAGE_SIZE - 1);
    for (va = start; va < end; va += PAGE_SIZE)
    {
        uint64_t *pte = vmm_pte_slot(pml4, va, 0);

        if (pte == NULL || !(*pte & PTE_PRESENT))
            continue;
        if ((*pte & PTE_USER) && !(*pte & PTE_GLOBAL))
            pmm_put_page(*pte & PTE_ADDR_MASK);
        *pte = 0;
        invlpg(va);
        if (va + PAGE_SIZE < va)
            break;
    }
}

static uint64_t g_fb_base;
static uint64_t g_fb_size;
static uint32_t g_fb_width;
static uint32_t g_fb_height;
static uint32_t g_fb_pitch;
static uint32_t g_fb_phys_w_mm;
static uint32_t g_fb_phys_h_mm;
/* 模式切换可能发生在别的 CPU 上，读侧（/dev/fb0、fbmap）必须看到
 * 同一组几何值，避免拿到「新宽度 + 旧高度」这种半更新快照 */
static spinlock_t g_fb_lock = SPINLOCK_INIT;

#define FB_DIM_MAX 8192u
#define FB_BYTES_MAX (64ULL * 1024ULL * 1024ULL)

static int fb_geometry_ok(uint32_t w, uint32_t h, uint32_t pitch_bytes)
{
    uint64_t bytes;

    if (w == 0 || h == 0 || w > FB_DIM_MAX || h > FB_DIM_MAX)
        return 0;
    if (pitch_bytes < (uint64_t)w * 4ULL || pitch_bytes > FB_DIM_MAX * 4u ||
        (pitch_bytes & 3u) != 0)
        return 0;
    bytes = (uint64_t)pitch_bytes * (uint64_t)h;
    if (bytes == 0 || bytes > FB_BYTES_MAX)
        return 0;
    return 1;
}

static int map_framebuffer(boot_info_t *boot)
{
    uint64_t base;
    uint64_t size;
    uint64_t pa;
    uint64_t end;
    uint32_t pitch_px;
    uint64_t flags;

    if (boot == NULL || boot->framebuffer_base == 0 ||
        boot->framebuffer_width == 0 || boot->framebuffer_height == 0)
    {
        return 0;
    }

    pitch_px = boot->framebuffer_pixels_per_scanline;
    if (pitch_px < boot->framebuffer_width || pitch_px > FB_DIM_MAX)
        pitch_px = boot->framebuffer_width;
    if (!fb_geometry_ok(boot->framebuffer_width, boot->framebuffer_height,
                        pitch_px * 4u))
    {
        log_failure("VMM", "bad framebuffer %ux%u pitch %u\n",
                    boot->framebuffer_width, boot->framebuffer_height,
                    pitch_px);
        return 0;
    }

    base = boot->framebuffer_base & ~(PAGE_SIZE - 1);
    size = (uint64_t)pitch_px * (uint64_t)boot->framebuffer_height * 4ULL;
    end = (boot->framebuffer_base + size + PAGE_SIZE - 1) & ~(PAGE_SIZE - 1);

    for (pa = base; pa < end; pa += PAGE_SIZE)
    {
        if (map_page(pa, pa, PTE_PRESENT | PTE_WRITABLE | PTE_WRITE_THROUGH) != 0)
        {
            log_failure("VMM", "map framebuffer failed at 0x%llx\n", pa);
            return -1;
        }
    }

    /* 映射完成后再发布几何信息：读者要么看到旧快照（旧映射仍有效），
     * 要么看到完整的新快照，不会拿到「新地址 + 未映射页」 */
    flags = spin_lock_irqsave(&g_fb_lock);
    g_fb_base = boot->framebuffer_base;
    g_fb_size = size;
    g_fb_width = boot->framebuffer_width;
    g_fb_height = boot->framebuffer_height;
    g_fb_pitch = pitch_px * 4u;
    g_fb_phys_w_mm = boot->framebuffer_phys_w_mm;
    g_fb_phys_h_mm = boot->framebuffer_phys_h_mm;
    spin_unlock_irqrestore(&g_fb_lock, flags);

    log_success("VMM", "framebuffer 0x%llx size=0x%llx (%ux%u)\n",
                boot->framebuffer_base, size,
                boot->framebuffer_width, boot->framebuffer_height);
    return 0;
}

int vmm_framebuffer_resize(uint64_t base, uint32_t w, uint32_t h)
{
    uint64_t size;
    uint64_t pa;
    uint64_t end;
    uint64_t flags;

    if (base == 0 || !fb_geometry_ok(w, h, w * 4u))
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
    flags = spin_lock_irqsave(&g_fb_lock);
    g_fb_base = base;
    g_fb_size = size;
    g_fb_width = w;
    g_fb_height = h;
    g_fb_pitch = w * 4u;
    spin_unlock_irqrestore(&g_fb_lock, flags);
    log_success("VMM", "framebuffer resized 0x%llx (%ux%u)\n", base, w, h);
    return 0;
}

void vmm_framebuffer_info(uint64_t *base_out, uint64_t *size_out,
                          uint32_t *width_out, uint32_t *height_out,
                          uint32_t *pitch_out, uint32_t *phys_w_mm_out,
                          uint32_t *phys_h_mm_out)
{
    uint64_t base;
    uint64_t size;
    uint32_t width;
    uint32_t height;
    uint32_t pitch;
    uint32_t pw;
    uint32_t ph;
    uint64_t flags;

    flags = spin_lock_irqsave(&g_fb_lock);
    base = g_fb_base;
    size = g_fb_size;
    width = g_fb_width;
    height = g_fb_height;
    pitch = g_fb_pitch;
    pw = g_fb_phys_w_mm;
    ph = g_fb_phys_h_mm;
    spin_unlock_irqrestore(&g_fb_lock, flags);

    if (base_out != NULL)
        *base_out = base;
    if (size_out != NULL)
        *size_out = size;
    if (width_out != NULL)
        *width_out = width;
    if (height_out != NULL)
        *height_out = height;
    if (pitch_out != NULL)
        *pitch_out = pitch;
    if (phys_w_mm_out != NULL)
        *phys_w_mm_out = pw;
    if (phys_h_mm_out != NULL)
        *phys_h_mm_out = ph;
}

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
        return 0;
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
    load_cr3((uint64_t)(uintptr_t)root);
    g_active_pml4[cpu] = root;
}

void unmap_user_range(uint64_t start, uint64_t end)
{
    uint64_t *root = vmm_active_pml4();
    uint64_t va;

    if (root == NULL)
        return;
    /* 高地址用户映射（如 mmap 页）由显式 pml4 版本处理，这里只服务低地址映像。 */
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
            break;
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
            pmm_put_page(e & PTE_ADDR_MASK);
        pt[(va >> 12) & 0x1FF] = 0;
        invlpg(va);
    }
}

/* 为当前进程在 mmap 区预留页表并映射匿名零页；半途失败回滚已分配页。 */
int vmm_map_user_anon(uint64_t *pml4, uint64_t start, uint64_t length,
                      int writable)
{
    uint64_t end;
    uint64_t va;

    if (pml4 == NULL || length == 0 ||
        (start & (PAGE_SIZE - 1)) != 0 || (length & (PAGE_SIZE - 1)) != 0)
        return -1;
    end = start + length;
    if (end < start)
        return -1;
    for (va = start; va < end; va += PAGE_SIZE)
    {
        uint64_t *pte = vmm_pte_slot(pml4, va, 1);
        uint64_t pa;

        if (pte == NULL)
            goto fail;
        if (*pte & PTE_PRESENT)
            goto fail;
        pa = alloc_page();
        if (pa == 0 || pa == PMM_INVALID_ADDR)
            goto fail;
        kernel_memset((void *)(uintptr_t)pa, 0, (uint32_t)PAGE_SIZE);
        *pte = (pa & PTE_ADDR_MASK) | PTE_PRESENT | PTE_USER |
               (writable ? PTE_WRITABLE : 0);
        invlpg(va);
    }
    return 0;
fail:
    unmap_user_pages_in(pml4, start, va);
    return -1;
}

void vmm_unmap_user_mapping(uint64_t *pml4, uint64_t start, uint64_t length)
{
    uint64_t end;

    if (pml4 == NULL || length == 0)
        return;
    start &= ~(PAGE_SIZE - 1);
    end = (start + length + PAGE_SIZE - 1) & ~(PAGE_SIZE - 1);
    if (end <= start)
        return;
    unmap_user_pages_in(pml4, start, end);
}

/* fork 时把 mmap 页共享给子进程，并给双方打上 COW 只读位。 */
int vmm_clone_user_mapping(uint64_t *dst_pml4, uint64_t *src_pml4,
                           uint64_t start, uint64_t length)
{
    uint64_t end;
    uint64_t va;
    uint64_t max_phys;

    if (dst_pml4 == NULL || src_pml4 == NULL || length == 0 ||
        (start & (PAGE_SIZE - 1)) != 0 || (length & (PAGE_SIZE - 1)) != 0)
        return -1;
    end = start + length;
    if (end < start)
        return -1;
    max_phys = pmm_total_pages() * PAGE_SIZE;
    for (va = start; va < end; va += PAGE_SIZE)
    {
        uint64_t *spte = vmm_pte_slot(src_pml4, va, 0);
        uint64_t *dpte;
        uint64_t le;
        uint64_t phys;

        if (spte == NULL || !(*spte & PTE_PRESENT))
            continue;
        le = *spte;
        if (!(le & PTE_USER) || (le & PTE_GLOBAL))
            continue;
        dpte = vmm_pte_slot(dst_pml4, va, 1);
        if (dpte == NULL)
            return -1;
        phys = le & PTE_ADDR_MASK;
        if (phys < max_phys)
        {
            pmm_ref_inc(phys);
            if ((le & PTE_WRITABLE) || (le & PTE_COW))
            {
                uint64_t shared = (le & ~PTE_WRITABLE) | PTE_COW;

                *spte = shared;
                *dpte = shared;
            }
            else
            {
                *dpte = le;
            }
        }
        else
        {
            *dpte = le;
        }
    }
    return 0;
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

    pml4_page = (void *)alloc_page();
    if (pml4_page == NULL)
    {
        log_failure("VMM", "init failed: no page for PML4\n");
        return;
    }

    kernel_memset(pml4_page, 0, (uint32_t)PAGE_SIZE);
    kernel_pml4 = (uint64_t *)pml4_page;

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
    g_active_pml4[0] = kernel_pml4;

    log_success("VMM", "CR3=0x%llx identity 0x0-0x%llx kernel virt=0x%llx phys=0x%llx-0x%llx\n",
                read_cr3(), phys_end,
                kernel_virt_start(), kernel_phys_start(), kernel_phys_end());
}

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
        return 0;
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
        dst_pd[pdi] = ((uint64_t)(uintptr_t)dpt) | PTE_PRESENT | PTE_WRITABLE | PTE_USER;
        for (li = 0; li < 512; li++)
        {
            uint64_t le = spt[li];

            if (!(le & PTE_PRESENT) || (le & PTE_HUGE))
                continue;
            if (le & PTE_GLOBAL)
                continue;
            if (!(le & PTE_USER))
            {
                dpt[li] = le;
                continue;
            }
            {
                uint64_t phys = le & PTE_ADDR_MASK;

                if (phys < pmm_total_pages() * PAGE_SIZE)
                {
                    pmm_ref_inc(phys);
                    if ((le & PTE_WRITABLE) || (le & PTE_COW))
                    {
                        uint64_t shared = (le & ~PTE_WRITABLE) | PTE_COW;

                        spt[li] = shared;
                        dpt[li] = shared;
                    }
                    else
                        dpt[li] = le;
                }
                else
                    dpt[li] = le; /* 管理范围外（设备映射）：原样共享、不计数 */
            }
        }
    }
    return 0;
}

void vmm_flush_tlb_all()
{
    flush_tlb_all();
}

int vmm_user_addr_valid(uint64_t vaddr)
{
    return (vaddr >= USER_IMAGE_BASE && vaddr < USER_IMAGE_END) ||
           (vaddr >= USER_MMAP_BASE && vaddr < USER_MMAP_END) ||
           (vaddr >= USER_STACK_LIMIT && vaddr < USER_STACK_TOP);
}

int vmm_user_page_ok(uint64_t vaddr, int for_write)
{
    task_t *cur = sched_current();
    uint64_t *root;
    uint64_t *tbl;
    uint64_t e;

    if (!vmm_user_addr_valid(vaddr))
        return 0;
    root = (cur != NULL && cur->pgdir != NULL) ? cur->pgdir : vmm_active_pml4();
    if (root == NULL)
        return 0;

    e = root[(vaddr >> 39) & 0x1FF];
    if (!(e & PTE_PRESENT))
        return 0;
    tbl = table_from_entry(e);
    if (tbl == NULL)
        return 0;

    e = tbl[(vaddr >> 30) & 0x1FF];
    if (!(e & PTE_PRESENT))
        return 0;
    if (e & PTE_HUGE) /* 1G 页：PD 层即叶子 */
        return !for_write || (e & PTE_WRITABLE) != 0;
    tbl = table_from_entry(e);
    if (tbl == NULL)
        return 0;

    e = tbl[(vaddr >> 21) & 0x1FF];
    if (!(e & PTE_PRESENT))
        return 0;
    if (e & PTE_HUGE) /* 2M 页 */
        return !for_write || (e & PTE_WRITABLE) != 0;
    tbl = table_from_entry(e);
    if (tbl == NULL)
        return 0;

    e = tbl[(vaddr >> 12) & 0x1FF];
    if (!(e & PTE_PRESENT))
        return 0;
    /* COW 共享页在 PTE 上是只读的，但内核实写它时缺页处理会先复制一份，
     * 所以对 for_write 也算可用 */
    if (for_write && !(e & PTE_WRITABLE) && !(e & PTE_COW))
        return 0;
    return 1;
}

int vmm_handle_cow_fault(uint64_t cr2, uint64_t err)
{
    task_t *cur = sched_current();
    uint64_t *root;
    uint64_t *pdpt;
    uint64_t *pd;
    uint64_t *pt;
    uint64_t *ptep;
    uint64_t e;
    uint64_t phys;

    if (cur == NULL || cur->pgdir == NULL)
        return -1;
    if (!vmm_user_addr_valid(cr2))
        return -1;
    /* 只接管"已映射页上的写访问"（P=1 且 W=1）；其余交给原有异常路径 */
    if ((err & 0x3) != 0x3)
        return -1;

    root = cur->pgdir;
    if (!(root[(cr2 >> 39) & 0x1FF] & PTE_PRESENT))
        return -1;
    pdpt = table_from_entry(root[(cr2 >> 39) & 0x1FF]);
    if (pdpt == NULL || !(pdpt[(cr2 >> 30) & 0x1FF] & PTE_PRESENT))
        return -1;
    pd = table_from_entry(pdpt[(cr2 >> 30) & 0x1FF]);
    if (pd == NULL || !(pd[(cr2 >> 21) & 0x1FF] & PTE_PRESENT))
        return -1;
    pt = table_from_entry(pd[(cr2 >> 21) & 0x1FF]);
    if (pt == NULL)
        return -1;
    ptep = &pt[(cr2 >> 12) & 0x1FF];
    e = *ptep;
    if (!(e & PTE_PRESENT) || !(e & PTE_COW))
        return -1;

    phys = e & PTE_ADDR_MASK;
    if (pmm_ref_count(phys) <= 1)
    {
        /* 已是独占（对方都已退出/解除共享）：免拷贝，直接恢复可写 */
        *ptep = (e | PTE_WRITABLE) & ~PTE_COW;
    }
    else
    {
        uint64_t np = alloc_page();

        if (np == PMM_INVALID_ADDR)
            return -1;
        kernel_memcpy((void *)(uintptr_t)np, (void *)(uintptr_t)phys,
                      (uint32_t)PAGE_SIZE);
        *ptep = (e & ~PTE_ADDR_MASK & ~PTE_COW) | PTE_WRITABLE | np;
        pmm_put_page(phys);
    }
    invlpg(cr2);
    return 0;
}

/* 需求分页缺页处理：cr2 命中的页还从没驻留过（exec 只登记了段表）。
 * 在当前任务的段表里找覆盖本页的段，后者覆盖前者时以靠后段为准（与
 * 装载时逐段覆盖的语义一致）；算出文件偏移后从影像句柄现读一份，剩余
 * 部分保持零（BSS 与段尾），按段的可写性写好 PTE 后让指令重试。
 * 句柄是 fork 出来的子任务时为空：第一次缺页按保存的路径自开一支，
 * 不与父进程共享带读位置的句柄。地址不属于任何段就不是本处理器该管的。 */
int vmm_handle_demand_fault(uint64_t cr2, uint64_t err)
{
    task_t *cur = sched_current();
    const img_seg_t *seg = NULL;
    uint64_t page_va;
    uint64_t flags;

    if (cur == NULL || cur->pgdir == NULL)
        return -1;
    if (cur->img_segs == NULL || cur->img_seg_count == 0)
        return -1;
    if (cr2 < USER_IMAGE_BASE || cr2 >= USER_IMAGE_END)
        return -1;
    /* 只接管"页不在场"（error 的 P 位为 0）；权限型缺页原样外抛 */
    if (err & 0x1)
        return -1;

    page_va = cr2 & ~(PAGE_SIZE - 1);
    {
        uint32_t i;

        for (i = 0; i < cur->img_seg_count; i++)
        {
            const img_seg_t *s = &cur->img_segs[i];
            uint64_t seg_end = s->vaddr + ((s->memsz + PAGE_SIZE - 1) &
                                           ~(PAGE_SIZE - 1));

            if (page_va >= s->vaddr && page_va < seg_end)
                seg = s;
        }
    }
    if (seg == NULL)
        return -1;

    if (cur->img_file == NULL)
    {
        if (cur->img_path == NULL ||
            vfs_open(cur->img_path, VFS_O_RDONLY, &cur->img_file) != VFS_OK)
            return -1;
    }

    {
        uint64_t np = alloc_page();
        uint64_t in_seg;
        uint64_t nread = 0;

        if (np == PMM_INVALID_ADDR)
            return -1;
        kernel_memset((void *)(uintptr_t)np, 0, (uint32_t)PAGE_SIZE);
        in_seg = page_va - seg->vaddr;
        if (in_seg < seg->filesz)
        {
            nread = seg->filesz - in_seg;
            if (nread > PAGE_SIZE)
                nread = PAGE_SIZE;
            if (vfs_seek(cur->img_file,
                         (int64_t)(seg->off + in_seg), VFS_SEEK_SET) < 0 ||
                vfs_read(cur->img_file, (void *)(uintptr_t)np, nread) !=
                    (int64_t)nread)
            {
                free_page(np);
                return -1;
            }
        }
        flags = PTE_PRESENT | PTE_USER | (seg->writable ? PTE_WRITABLE : 0);
        if (map_page_in(cur->pgdir, page_va, np, flags) != 0)
        {
            free_page(np);
            return -1;
        }
    }
    return 0;
}

/* 栈向下按需求页扩展：仅对区间 [USER_STACK_LIMIT, USER_STACK_TOP) 内
 * 尚未驻留的页补一页可写零页；低于下限的访问仍由异常路径杀进程。 */
int vmm_handle_stack_fault(uint64_t cr2, uint64_t err)
{
    task_t *cur = sched_current();
    uint64_t page_va;
    uint64_t pa;

    if (cur == NULL || cur->pgdir == NULL)
        return -1;
    if (err & 0x1) /* 已映射页的权限/COW 故障不归栈扩展处理 */
        return -1;
    page_va = cr2 & ~(PAGE_SIZE - 1);
    if (page_va < USER_STACK_LIMIT || page_va >= USER_STACK_TOP)
        return -1;
    pa = alloc_page();
    if (pa == 0 || pa == PMM_INVALID_ADDR)
        return -1;
    kernel_memset((void *)(uintptr_t)pa, 0, (uint32_t)PAGE_SIZE);
    if (map_page_in(cur->pgdir, page_va, pa,
                    PTE_PRESENT | PTE_USER | PTE_WRITABLE) != 0)
    {
        free_page(pa);
        return -1;
    }
    return 0;
}

static void free_user_pdpt_tree(uint64_t *pdpt)
{
    int pdpti;
    int pdi;
    int li;

    if (pdpt == NULL)
        return;
    for (pdpti = 0; pdpti < 512; pdpti++)
    {
        uint64_t pdpte = pdpt[pdpti];
        uint64_t *pd;

        if (!(pdpte & PTE_PRESENT) || (pdpte & PTE_HUGE))
            continue;
        pd = table_from_entry(pdpte);
        if (pd == NULL)
            continue;
        for (pdi = 0; pdi < 512; pdi++)
        {
            uint64_t pde = pd[pdi];
            uint64_t *pt;

            if (!(pde & PTE_PRESENT) || (pde & PTE_HUGE))
                continue;
            pt = table_from_entry(pde);
            if (pt == NULL)
                continue;
            for (li = 0; li < 512; li++)
            {
                uint64_t le = pt[li];

                if ((le & PTE_PRESENT) && (le & PTE_USER) &&
                    !(le & PTE_HUGE) && !(le & PTE_GLOBAL))
                    pmm_put_page(le & PTE_ADDR_MASK);
            }
            free_page((uint64_t)(uintptr_t)pt);
        }
        free_page((uint64_t)(uintptr_t)pd);
    }
    free_page((uint64_t)(uintptr_t)pdpt);
}

static void free_user_high_entries(uint64_t *pml4)
{
    int i;

    if (pml4 == NULL)
        return;
    for (i = 1; i < 256; i++)
    {
        uint64_t e = pml4[i];
        uint64_t *pdpt;

        if (!(e & PTE_PRESENT) || !(e & PTE_USER) || (e & PTE_HUGE))
            continue;
        pdpt = table_from_entry(e);
        if (pdpt != NULL)
            free_user_pdpt_tree(pdpt);
        pml4[i] = 0;
    }
}

void vmm_clear_user_high(uint64_t *pml4)
{
    free_user_high_entries(pml4);
    flush_tlb_all();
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
                                pmm_put_page(le & PTE_ADDR_MASK);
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
    /* 低半区其余用户 PML4 项（显存高地址窗等）是进程独占分配的，
     * 与内核共享的 PML4 项（无 PTE_USER）区分后整棵释放。 */
    free_user_high_entries(pml4);
    free_page((uint64_t)(uintptr_t)pml4);
}
