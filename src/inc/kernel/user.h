#ifndef CSOS_USER_H
#define CSOS_USER_H

#include <stdint.h>

/* 用户虚拟地址空间采用低半区布局，各区域互不重叠：
 *   0x0000000040000000 - 0x0000000080000000 : 映像/堆槽（PDPT 槽 1，1 GiB）
 *   0x00007FFFFF800000 - 0x00007FFFFFFFF000 : 高地址用户栈（8 MiB，向上为 Linux 风格栈顶）
 *   0x0000008000000000 - ... + USER_FB_MAX_SIZE : 独立高地址显存窗（PML4 槽 1）
 *   0x0000010000000000 - 0x0000010400000000 : 独立 mmap 区（PML4 槽 2，16 GiB）
 * 栈顶对齐 x86_64 Linux 的 TASK_SIZE_MAX - PAGE_SIZE，默认最大 8 MiB；
 * exec 先映射初始 128 KiB，栈向下访问缺页时按页动态扩展。 */
#define USER_STACK_TOP 0x00007FFFFFFFF000ULL
#define USER_STACK_MAX_SIZE (8ULL * 1024 * 1024)
#define USER_STACK_LIMIT (USER_STACK_TOP - USER_STACK_MAX_SIZE)
#define USER_STACK_VADDR USER_STACK_LIMIT
#define USER_STACK_INIT_SIZE (1024ULL * 1024)
#define USER_STACK_INIT_BASE (USER_STACK_TOP - USER_STACK_INIT_SIZE)

#define USER_IMAGE_BASE 0x40000000ULL
#define USER_IMAGE_END 0x80000000ULL
#define USER_FB_BASE 0x0000008000000000ULL
#define USER_FB_MAX_SIZE (0x2000000ULL)
#define USER_MMAP_BASE 0x0000010000000000ULL
#define USER_MMAP_SIZE (0x400000000ULL) /* 16 GiB */
#define USER_MMAP_END (USER_MMAP_BASE + USER_MMAP_SIZE)

#define EXEC_MAX_ARGS 256
#define EXEC_MAX_ENVP 256
#define EXEC_ARG_BUDGET (256ULL * 1024)
#define EXEC_STACK_BUDGET \
    (EXEC_ARG_BUDGET + (EXEC_MAX_ARGS + EXEC_MAX_ENVP + 3ULL) * 8ULL + 64ULL)

/* ---- 需求分页的映像段表 ----
 * exec 装载时只登记这些条目，不预先读入段内容；任务运行中触到某个
 * 未驻留的段页时，缺页处理按此表从影像文件现读一页填上。段表和打开
 * 的影像句柄随任务走（见 task 中的 img_* 字段），fork 复制、exec 替换、
 * 任务回收释放，生命周期由下面三个函数统一管理。 */
struct vfs_file;

typedef struct img_seg
{
    uint64_t vaddr;  /* 段起始虚拟地址（已按页向下对齐） */
    uint64_t off;    /* vaddr 对应的文件偏移（同样按页对齐减下来的） */
    uint64_t filesz; /* 自 vaddr 起的文件字节数（含对齐填充的头部） */
    uint64_t memsz;  /* 自 vaddr 起的内存字节数（>= filesz，尾巴是 BSS） */
    int writable;    /* 段可写（PT_LOAD 的 PF_W） */
} img_seg_t;

struct task;

/* mmap 区域描述（每个任务一条按 start 排序的链表） */
typedef struct mmap_region
{
    uint64_t start;
    uint64_t length;
    int prot;
    struct mmap_region *next;
} mmap_region_t;

/* 释放任务的所有 mmap 区域描述（页表/物理页由 VMM 释放 pml4 时回收） */
void user_mmap_release(struct task *t);

/* fork：克隆父任务的 mmap 区域描述并把已映射页按 COW 共享给子任务 */
int user_mmap_clone(struct task *child, struct task *parent);

/* 接管已组装好的段表与影像路径，安装到任务上（先释放该任务旧的映像资源）；
 * 句柄 f 的所有权一并转交（NULL 表示留待缺页时按 img_path 懒打开）。 */
void user_img_install(struct task *t, img_seg_t *segs, uint32_t nsegs,
                      const char *path, struct vfs_file *f);

/* fork：把父任务的段表与路径拷贝给子任务。影像句柄不共享（双方文件
 * 偏移会相争），子的 img_file 留空，第一次缺页时自己按路径打开。 */
int user_img_inherit(struct task *child, struct task *parent);

/* 回收任务的映像资源（关闭句柄、释放段表与路径）；未安装过时无副作用，
 * 供任务回收与 exec 换装共用。 */
void user_img_release(struct task *t);

/* 内核内部入口：加载并进入用户态（不返回），仅内核侧使用 */
void user_enter_init(const char *init_path);

/* execve 内核侧装载并替换用户地址空间。 */
/* 成功返回 0 并输出新入口和栈顶。 */
/* 失败返回 -1，原程序不受影响。 */
int user_exec_replace(const char *kpath, char *const kargv[], int kargc,
                      char *const kenvp[], int kenvc,
                      uint64_t *entry_out, uint64_t *rsp_out);

#endif
