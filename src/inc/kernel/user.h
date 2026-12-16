#ifndef CSOS_USER_H
#define CSOS_USER_H

#include <stdint.h>

/* 用户虚拟地址空间采用低半区布局：
 *   0x0000000040000000 - 0x0000000080000000 : 1 GiB 映像/栈/堆槽（PDPT 槽 1）
 *   0x0000008000000000 - ... + USER_FB_MAX_SIZE : 独立高地址显存窗（PML4 槽 1）
 * 显存窗口不再与用户映像/堆重叠，堆可一直增长到 USER_IMAGE_END。 */
#define USER_STACK_VADDR 0x40001000ULL
#define USER_STACK_TOP (USER_STACK_VADDR + 0x1000ULL)

#define USER_IMAGE_BASE 0x40000000ULL
#define USER_IMAGE_END 0x80000000ULL
#define USER_FB_BASE 0x0000008000000000ULL
#define USER_FB_MAX_SIZE (0x2000000ULL)

#define EXEC_MAX_ARGS 16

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
