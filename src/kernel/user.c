#include <kernel/user.h>
#include <kernel/elf.h>
#include <kernel/memory/pmm.h>
#include <kernel/memory/vmm.h>
#include <kernel/memory/heap.h>
#include <kernel/serial.h>
#include <kernel/panic.h>
#include <kernel/string.h>
#include <kernel/syscall.h>
#include <kernel/sched.h>
#include <kernel/signal.h>
#include <kernel/tss.h>
#include <kernel/gfx/console.h>
#include <kernel/fs/vfs.h>
#include <kernel/kernel_layout.h>

extern void enter_user(uint64_t rip, uint64_t rsp);

#define ELF_MAX_FILE_SIZE (USER_IMAGE_END - USER_IMAGE_BASE)
#define ELF_MAX_SEG_MEMSZ (USER_IMAGE_END - USER_IMAGE_BASE)
#define ELF_MAX_SEGS 32

static void user_halt(const char *msg)
{
    panic("%s", msg);
}

static void raw_copy(uint8_t *dst, const uint8_t *src, uint64_t n)
{
    uint64_t i;

    for (i = 0; i < n; i++)
        dst[i] = src[i];
}

static uint64_t align_down_u64(uint64_t v, uint64_t a)
{
    return v & ~(a - 1);
}

static uint64_t align_up_u64(uint64_t v, uint64_t a)
{
    return (v + a - 1) & ~(a - 1);
}

static int user_range_ok(uint64_t vaddr, uint64_t size)
{
    if (size == 0)
        return 0;
    if (vaddr + size < vaddr)
        return 0;
    if (vaddr < USER_IMAGE_BASE || vaddr + size > USER_IMAGE_END)
        return 0;
    return 1;
}

static char *img_strdup(const char *s)
{
    uint64_t n = 0;
    char *p;

    if (s == NULL)
        return NULL;
    while (s[n] != '\0')
        n++;
    p = (char *)kmalloc((size_t)(n + 1));
    if (p == NULL)
        return NULL;
    kernel_memcpy(p, (void *)s, (size_t)(n + 1));
    return p;
}

void user_img_release(task_t *t)
{
    if (t == NULL)
        return;
    if (t->img_file != NULL)
    {
        vfs_close(t->img_file);
        t->img_file = NULL;
    }
    if (t->img_segs != NULL)
    {
        kfree(t->img_segs);
        t->img_segs = NULL;
    }
    if (t->img_path != NULL)
    {
        kfree(t->img_path);
        t->img_path = NULL;
    }
    t->img_seg_count = 0;
}

void user_img_install(task_t *t, img_seg_t *segs, uint32_t nsegs,
                      const char *path, vfs_file_t *f)
{
    if (t == NULL)
        return;
    /* 旧映像资源先整体退场（exec 换装路径正是靠这一步交接） */
    user_img_release(t);
    t->img_segs = segs;
    t->img_seg_count = nsegs;
    t->img_path = img_strdup(path);
    t->img_file = f;
}

int user_img_inherit(task_t *child, task_t *parent)
{
    img_seg_t *copy;

    if (child == NULL || parent == NULL)
        return -1;
    child->img_segs = NULL;
    child->img_seg_count = 0;
    child->img_path = NULL;
    child->img_file = NULL;
    if (parent->img_segs == NULL || parent->img_seg_count == 0)
        return 0;
    copy = (img_seg_t *)kmalloc(
        (size_t)parent->img_seg_count * sizeof(img_seg_t));
    if (copy == NULL)
        return -1;
    kernel_memcpy(copy, parent->img_segs,
                  (size_t)parent->img_seg_count * sizeof(img_seg_t));
    child->img_segs = copy;
    child->img_seg_count = parent->img_seg_count;
    /* 影像句柄不能传给子：两个任务共用一支带读写位置的句柄会扯错
     * 彼此的偏移。子的 img_file 留空，第一次缺页时按路径自开一支。 */
    if (parent->img_path != NULL)
        child->img_path = img_strdup(parent->img_path);
    return 0;
}

/* 从 phdr 数组收集 LOAD 段表（需求分页装载的第一步：只登记段，不读
 * 段内容、不映射任何页）。逐项检查沿用此前装载时的全部边界规则：
 * filesz<=memsz、段文件范围不越 EOF、vaddr 落在用户映像窗内且不与
 * framebuffer 窗口重叠，并要求 e_entry 落在某个 LOAD 段里。 */
void user_mmap_release(task_t *t)
{
    mmap_region_t *r;

    if (t == NULL)
        return;
    r = t->mmap_regions;
    t->mmap_regions = NULL;
    while (r != NULL)
    {
        mmap_region_t *next = r->next;

        kfree(r);
        r = next;
    }
}

int user_mmap_clone(task_t *child, task_t *parent)
{
    mmap_region_t *r;
    mmap_region_t *tail = NULL;

    if (child == NULL || parent == NULL)
        return -1;
    child->mmap_regions = NULL;
    for (r = parent->mmap_regions; r != NULL; r = r->next)
    {
        mmap_region_t *n = (mmap_region_t *)kmalloc(sizeof(*n));

        if (n == NULL)
            goto fail;
        n->start = r->start;
        n->length = r->length;
        n->prot = r->prot;
        n->next = NULL;
        if (tail != NULL)
            tail->next = n;
        else
            child->mmap_regions = n;
        tail = n;
        if (vmm_clone_user_mapping(child->pgdir, parent->pgdir, r->start,
                                   r->length) != 0)
            goto fail;
    }
    return 0;
fail:
    user_mmap_release(child);
    return -1;
}

static int elf_collect_segs(const elf64_ehdr_t *e, const elf64_phdr_t *ph,
                            uint64_t file_size, img_seg_t *segs,
                            uint32_t max_segs, uint32_t *nsegs_out,
                            uint64_t *end_out)
{
    uint16_t i;
    uint32_t n_load = 0;
    uint64_t image_end = 0;

    for (i = 0; i < e->e_phnum; i++)
    {
        if (ph[i].p_type != PT_LOAD)
        {
            if (ph[i].p_type == PT_INTERP)
                log_failure("USER", "ELF needs INTERP (dynamic), not supported\n");
            continue;
        }

        if (ph[i].p_filesz > ph[i].p_memsz)
        {
            log_failure("USER", "ELF bad filesz>memsz\n");
            return -1;
        }
        if (ph[i].p_memsz > ELF_MAX_SEG_MEMSZ)
        {
            log_failure("USER", "ELF segment too large\n");
            return -1;
        }
        if (ph[i].p_offset + ph[i].p_filesz > file_size ||
            ph[i].p_offset + ph[i].p_filesz < ph[i].p_offset)
        {
            log_failure("USER", "ELF segment past EOF\n");
            return -1;
        }
        if (!user_range_ok(ph[i].p_vaddr, ph[i].p_memsz))
        {
            log_failure("USER", "ELF bad vaddr=0x%llx memsz=0x%llx\n",
                        (unsigned long long)ph[i].p_vaddr,
                        (unsigned long long)ph[i].p_memsz);
            return -1;
        }
        {
            uint64_t seg_end = align_up_u64(ph[i].p_vaddr + ph[i].p_memsz, PAGE_SIZE);

            if (seg_end > image_end)
                image_end = seg_end;
        }
        if (n_load >= max_segs)
        {
            log_failure("USER", "ELF too many LOAD segments\n");
            return -1;
        }
        /* 按页对齐把段头页边补进区间：段表三项自页对齐的 vaddr 起算，
         * 缺页时用 (cr2 的页 - vaddr) 直接定位文件偏移 */
        {
            uint64_t head_slack = ph[i].p_vaddr & (PAGE_SIZE - 1);

            if (ph[i].p_offset < head_slack)
            {
                log_failure("USER", "ELF segment offset too small\n");
                return -1;
            }
            segs[n_load].vaddr = align_down_u64(ph[i].p_vaddr, PAGE_SIZE);
            segs[n_load].off = ph[i].p_offset - head_slack;
            segs[n_load].filesz = ph[i].p_filesz + head_slack;
            segs[n_load].memsz = ph[i].p_memsz + head_slack;
            segs[n_load].writable = (ph[i].p_flags & PF_W) != 0;
        }
        log_success("USER", "SEGTAB vaddr=0x%llx filesz=0x%llx memsz=0x%llx flags=%u\n",
                    (unsigned long long)ph[i].p_vaddr,
                    (unsigned long long)ph[i].p_filesz,
                    (unsigned long long)ph[i].p_memsz,
                    (unsigned)ph[i].p_flags);
        n_load++;
    }

    if (n_load == 0)
    {
        log_failure("USER", "ELF has no LOAD segments\n");
        return -1;
    }

    {
        int ok = 0;

        for (i = 0; i < e->e_phnum; i++)
        {
            if (ph[i].p_type != PT_LOAD)
                continue;
            if (e->e_entry >= ph[i].p_vaddr &&
                e->e_entry < ph[i].p_vaddr + ph[i].p_memsz)
            {
                ok = 1;
                break;
            }
        }
        if (!ok)
        {
            log_failure("USER", "ELF entry outside LOAD\n");
            return -1;
        }
    }

    *nsegs_out = n_load;
    if (end_out != NULL)
        *end_out = image_end;
    return 0;
}

static int check_ehdr(const elf64_ehdr_t *e, uint64_t file_size)
{
    if (e->e_ident[0] != ELF_MAGIC0 || e->e_ident[1] != ELF_MAGIC1 ||
        e->e_ident[2] != ELF_MAGIC2 || e->e_ident[3] != ELF_MAGIC3)
    {
        log_failure("USER", "ELF bad magic\n");
        return -1;
    }
    if (e->e_ident[4] != ELFCLASS64 || e->e_ident[5] != ELFDATA2LSB ||
        e->e_ident[6] != EV_CURRENT)
    {
        log_failure("USER", "ELF only support 64-bit LE v1\n");
        return -1;
    }
    if (e->e_type != ET_EXEC)
    {
        log_failure("USER", "ELF type=%u not EXEC (no DYN/PIE yet)\n", e->e_type);
        return -1;
    }
    if (e->e_machine != EM_X86_64)
    {
        log_failure("USER", "ELF machine != x86-64\n");
        return -1;
    }
    if (e->e_phentsize != sizeof(elf64_phdr_t))
    {
        log_failure("USER", "ELF bad phentsize\n");
        return -1;
    }
    if (e->e_phnum == 0 || e->e_phnum > ELF_MAX_SEGS)
    {
        log_failure("USER", "ELF bad phnum=%u\n", e->e_phnum);
        return -1;
    }
    if (e->e_phoff + (uint64_t)e->e_phnum * sizeof(elf64_phdr_t) > file_size)
    {
        log_failure("USER", "ELF phdr past EOF\n");
        return -1;
    }
    if (e->e_entry < PAGE_SIZE || e->e_entry >= (uint64_t)0x0000800000000000ULL)
    {
        log_failure("USER", "ELF bad entry\n");
        return -1;
    }
    return 0;
}

/* 一次装载的结果：句柄保活在 file 中随任务走，段内容留到缺页时现读 */
typedef struct elf_image
{
    vfs_file_t *file;
    uint64_t file_size;
    img_seg_t *segs;
    uint32_t nsegs;
    uint64_t entry;
    uint64_t image_end;
} elf_image_t;

/* 打开 ELF 并完成需求分页装载的准备：校验 ELF 头、读入 phdr 并收集
 * LOAD 段表；不读任何段内容。成功时 file 句柄不关、所有权转交给调用方
 * （随段表一并安装到任务上）；失败自理清场。 */
static int elf_image_open(const char *path, elf_image_t *out)
{
    vfs_file_t *f = NULL;
    uint64_t file_size = 0;
    uint32_t is_dir = 0;
    elf64_ehdr_t e;
    elf64_phdr_t *ph = NULL;
    img_seg_t *segs = NULL;
    uint32_t nsegs = 0;
    uint64_t image_end = 0;
    int rc;

    if (path == NULL || path[0] == '\0' || out == NULL)
        return -1;

    rc = vfs_stat(path, &file_size, &is_dir);
    if (rc != VFS_OK)
    {
        log_failure("USER", "stat '%s' rc=%d\n", path, rc);
        return -1;
    }
    if (is_dir || file_size < sizeof(elf64_ehdr_t) ||
        file_size > ELF_MAX_FILE_SIZE)
    {
        log_failure("USER", "bad image size=%llu\n",
                    (unsigned long long)file_size);
        return -1;
    }

    rc = vfs_open(path, VFS_O_RDONLY, &f);
    if (rc != VFS_OK)
    {
        log_failure("USER", "open '%s' rc=%d\n", path, rc);
        return -1;
    }
    if (vfs_read(f, &e, sizeof(e)) != (int64_t)sizeof(e) ||
        check_ehdr(&e, file_size) != 0)
        goto bad_close;

    ph = (elf64_phdr_t *)kmalloc((size_t)e.e_phnum * sizeof(elf64_phdr_t));
    segs = (img_seg_t *)kmalloc((size_t)ELF_MAX_SEGS * sizeof(img_seg_t));
    if (ph == NULL || segs == NULL)
        goto bad_free;
    if (vfs_seek(f, (int64_t)e.e_phoff, VFS_SEEK_SET) < 0 ||
        vfs_read(f, ph, (uint64_t)e.e_phnum * sizeof(elf64_phdr_t)) !=
            (int64_t)((uint64_t)e.e_phnum * sizeof(elf64_phdr_t)))
    {
        log_failure("USER", "read phdr of '%s' failed\n", path);
        goto bad_free;
    }
    if (elf_collect_segs(&e, ph, file_size, segs, ELF_MAX_SEGS, &nsegs,
                         &image_end) != 0)
        goto bad_free;

    out->file = f;
    out->file_size = file_size;
    out->segs = segs;
    out->nsegs = nsegs;
    out->entry = e.e_entry;
    out->image_end = image_end;
    kfree(ph);
    return 0;

bad_free:
    if (ph != NULL)
        kfree(ph);
    if (segs != NULL)
        kfree(segs);
bad_close:
    vfs_close(f);
    return -1;
}

#define USER_STACK_INIT_PAGES (USER_STACK_INIT_SIZE / PAGE_SIZE)

static uint64_t *alloc_user_stack(void)
{
    uint64_t *stack_phys;
    uint64_t i;

    stack_phys = (uint64_t *)kmalloc(
        (size_t)USER_STACK_INIT_PAGES * sizeof(uint64_t));
    if (stack_phys == NULL)
        user_halt("FATAL: user stack table alloc failed\n");
    for (i = 0; i < USER_STACK_INIT_PAGES; i++)
    {
        uint64_t pa = alloc_page();
        uint64_t va = USER_STACK_INIT_BASE + i * PAGE_SIZE;

        if (pa == 0 || pa == PMM_INVALID_ADDR)
            user_halt("FATAL: user stack alloc failed\n");
        kernel_memset((void *)(uintptr_t)pa, 0, (uint32_t)PAGE_SIZE);
        if (map_page(va, pa, PTE_PRESENT | PTE_WRITABLE | PTE_USER) != 0)
            user_halt("FATAL: map user stack failed\n");
        stack_phys[i] = pa;
    }
    return stack_phys;
}

static void stack_copy_to(const uint64_t stack_phys[], uint64_t uoff,
                          const void *src, uint64_t len)
{
    const uint8_t *s = (const uint8_t *)src;

    while (len > 0)
    {
        uint64_t page = uoff / PAGE_SIZE;
        uint64_t in = uoff % PAGE_SIZE;
        uint64_t chunk = PAGE_SIZE - in;
        uint8_t *dst;

        if (page >= USER_STACK_INIT_PAGES)
            user_halt("FATAL: exec stack underflow\n");
        if (chunk > len)
            chunk = (uint64_t)len;
        dst = (uint8_t *)(uintptr_t)stack_phys[page] + in;
        raw_copy(dst, s, chunk);
        uoff += chunk;
        s += chunk;
        len -= chunk;
    }
}

static void stack_store64(const uint64_t stack_phys[], uint64_t uoff,
                          uint64_t value)
{
    uint8_t b[8];
    uint32_t i;

    for (i = 0; i < 8; i++)
        b[i] = (uint8_t)(value >> (i * 8));
    stack_copy_to(stack_phys, uoff, b, 8);
}

static uint64_t exec_setup_stack(const uint64_t stack_phys[],
                                 char *const kargv[], int kargc,
                                 char *const kenvp[], int kenvc);

static void setup_kstack_and_enter(uint64_t rip)
{
    task_t *self = sched_current();
    void *kstack_page;
    uint64_t kstack_top;
    uint64_t *stack_phys;
    uint64_t user_rsp;

    stack_phys = alloc_user_stack();
    user_rsp = exec_setup_stack(stack_phys, NULL, 0, NULL, 0);
    kfree(stack_phys);

    if (self == NULL)
        user_halt("FATAL: no current task for init\n");
    kstack_page = (void *)alloc_pages(USER_KSTACK_PAGES);
    if (kstack_page == NULL)
        user_halt("FATAL: syscall kstack alloc failed\n");
    kernel_memset(kstack_page, 0, (uint32_t)USER_KSTACK_SIZE);
    self->kstack_page = kstack_page;

    kstack_top = (uint64_t)(uintptr_t)kstack_page + USER_KSTACK_SIZE;
    self->kstack_top = kstack_top;
    tss_set_rsp0(kstack_top);

    fb_console_clear_full();

    log_success("USER", "enter rip=0x%llx rsp=0x%llx rsp0=0x%llx\n",
                (unsigned long long)rip,
                (unsigned long long)user_rsp,
                (unsigned long long)kstack_top);

    enter_user(rip, user_rsp);
    user_halt("FATAL: enter_user returned\n");
}

static void heap_reset_for_task(task_t *self, uint64_t image_end)
{
    uint64_t base = align_up_u64(image_end, PAGE_SIZE);

    if (base < USER_IMAGE_BASE)
        base = USER_IMAGE_BASE;
    if (base > USER_IMAGE_END)
        base = USER_IMAGE_END;
    self->heap_base = base;
    self->heap_brk = base;
}

void user_enter_init(const char *init_path)
{
    task_t *self = sched_current();
    uint64_t *pgdir;
    elf_image_t eimg;

    if (init_path == NULL || init_path[0] == '\0')
        user_halt("FATAL: empty init path\n");
    if (self == NULL)
        user_halt("FATAL: no current task for init\n");

    pgdir = vmm_new_user_pml4(USER_IMAGE_BASE, USER_IMAGE_END);
    if (pgdir == NULL)
        user_halt("FATAL: init addr space alloc failed\n");
    self->pgdir = pgdir;
    if (signal_init_task(self) != 0)
        user_halt("FATAL: init signal state alloc failed\n");
    sched_set_init_task(self);
    vmm_switch_active(pgdir);

    log_success("USER", "loading init '%s'\n", init_path);
    if (elf_image_open(init_path, &eimg) != 0)
        user_halt("FATAL: load init failed\n");

    user_img_install(self, eimg.segs, eimg.nsegs, init_path, eimg.file);
    log_success("USER", "init '%s' mapped entry=0x%llx size=%llu\n",
                init_path, (unsigned long long)eimg.entry,
                (unsigned long long)eimg.file_size);
    heap_reset_for_task(self, eimg.image_end);
    setup_kstack_and_enter(eimg.entry);
}

static uint64_t exec_arg_len(const char *s)
{
    uint64_t n = 0;

    if (s == NULL)
        return (uint64_t)-1;
    while (n <= EXEC_ARG_BUDGET && s[n] != '\0')
        n++;
    if (n > EXEC_ARG_BUDGET)
        return (uint64_t)-1;
    return n + 1;
}

static uint64_t exec_strings_bytes(char *const args[], int n)
{
    uint64_t total = 0;
    int i;

    for (i = 0; i < n; i++)
    {
        uint64_t len = exec_arg_len(args[i]);

        if (len == (uint64_t)-1 || len > EXEC_ARG_BUDGET - total)
            return (uint64_t)-1;
        total += len;
    }
    return total;
}

static int exec_args_fit(char *const kargv[], int kargc,
                         char *const kenvp[], int kenvc)
{
    uint64_t a = exec_strings_bytes(kargv, kargc);
    uint64_t b = exec_strings_bytes(kenvp, kenvc);
    uint64_t ptrs = (uint64_t)(kargc + kenvc + 3) * 8ULL;

    if (a == (uint64_t)-1 || b == (uint64_t)-1)
        return -1;
    if (a > EXEC_ARG_BUDGET - b)
        return -1;
    if (a + b > USER_STACK_INIT_SIZE - ptrs)
        return -1;
    if (a + b + ptrs + 64ULL > EXEC_STACK_BUDGET)
        return -1;
    return 0;
}

static uint64_t exec_setup_stack(const uint64_t stack_phys[],
                                 char *const kargv[], int kargc,
                                 char *const kenvp[], int kenvc)
{
    uint64_t a = exec_strings_bytes(kargv, kargc);
    uint64_t b = exec_strings_bytes(kenvp, kenvc);
    uint64_t table_bytes = (uint64_t)(kargc + kenvc + 3) * 8ULL;
    uint64_t table_off;
    uint64_t str_off = USER_STACK_INIT_SIZE;
    int i;

    if (a == (uint64_t)-1 || b == (uint64_t)-1 ||
        a + b + table_bytes > USER_STACK_INIT_SIZE)
        user_halt("FATAL: exec stack overflow\n");
    table_off = (USER_STACK_INIT_SIZE - (a + b) - table_bytes) & ~15ULL;
    stack_store64(stack_phys, table_off, (uint64_t)kargc);
    for (i = 0; i < kargc; i++)
    {
        uint64_t len = exec_arg_len(kargv[i]);

        str_off -= len;
        stack_copy_to(stack_phys, str_off, kargv[i], len);
        stack_store64(stack_phys, table_off + (uint64_t)(1 + i) * 8ULL,
                      USER_STACK_INIT_BASE + str_off);
    }
    stack_store64(stack_phys, table_off + (uint64_t)(1 + kargc) * 8ULL, 0);
    for (i = 0; i < kenvc; i++)
    {
        uint64_t len = exec_arg_len(kenvp[i]);

        str_off -= len;
        stack_copy_to(stack_phys, str_off, kenvp[i], len);
        stack_store64(stack_phys, table_off + (uint64_t)(2 + kargc + i) * 8ULL,
                      USER_STACK_INIT_BASE + str_off);
    }
    stack_store64(stack_phys, table_off + (uint64_t)(2 + kargc + kenvc) * 8ULL,
                  0);
    return USER_STACK_INIT_BASE + table_off;
}

int user_exec_replace(const char *kpath, char *const kargv[], int kargc,
                      char *const kenvp[], int kenvc,
                      uint64_t *entry_out, uint64_t *rsp_out)
{
    elf_image_t eimg;
    uint64_t *stack_phys;
    vfs_stat_info_t st;
    int have_st;

    if (kpath == NULL || kpath[0] == '\0' || entry_out == NULL || rsp_out == NULL)
        return -1;
    if (kargc < 0 || kargc > EXEC_MAX_ARGS || kenvc < 0 || kenvc > EXEC_MAX_ENVP)
        return -1;
    if ((kargc > 0 && kargv == NULL) || (kenvc > 0 && kenvp == NULL))
        return -1;
    if (exec_args_fit(kargv, kargc, kenvp, kenvc) != 0)
        return -1;
    if (vfs_access(kpath, VFS_ACCESS_X_OK) != VFS_OK)
        return -1;
    have_st = (vfs_stat_info(kpath, &st) == VFS_OK);
    if (elf_image_open(kpath, &eimg) != 0)
        return -1;

    log_success("USER", "exec '%s'\n", kpath);
    if (have_st)
    {
        task_t *cur = sched_current();

        if (cur != NULL)
        {
            if ((st.mode & VFS_S_ISUID) != 0)
            {
                cur->euid = st.uid;
                cur->suid = st.uid;
            }
            if ((st.mode & VFS_S_ISGID) != 0)
            {
                cur->egid = st.gid;
                cur->sgid = st.gid;
            }
        }
    }
    user_mmap_release(sched_current());
    unmap_user_range(USER_IMAGE_BASE, USER_IMAGE_END);
    vmm_clear_user_high(sched_current()->pgdir);

    /* 段表与句柄安装到当前任务（内部先释放旧映像资源再接管新映像），
     * 页面不再预先装载，入口页由第一次取指时的 demand 缺页补上 */
    user_img_install(sched_current(), eimg.segs, eimg.nsegs, kpath, eimg.file);

    stack_phys = alloc_user_stack();
    heap_reset_for_task(sched_current(), eimg.image_end);
    /* exec 后新程序从干净的 FPU 状态开始，避免继承旧程序的 x87/SSE 现场 */
    fpu_state_init(sched_current()->fpu);
    fpu_restore(sched_current()->fpu);

    *entry_out = eimg.entry;
    *rsp_out = exec_setup_stack(stack_phys, kargv, kargc, kenvp, kenvc);
    kfree(stack_phys);
    return 0;
}
