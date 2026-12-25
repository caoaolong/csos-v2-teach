#ifndef CSOS_FD_H
#define CSOS_FD_H

#include <kernel/fs/vfs.h>

#define FD_MAX 256

struct task;

struct fd_entry
{
    vfs_file_t *vf;
    int refs;
};

typedef struct fd_entry fd_entry_t;

/* 为任务预开 0/1/2 标准流（独立 open，1/2 可分别重定向） */
void fd_init_std(struct task *t);

vfs_file_t *fd_get(int fd);

/* 安装已 open 的 vfs 句柄到当前任务最小空闲 fd；失败返回 -1（EMFILE/NOMEM） */
int fd_install(vfs_file_t *vf);

/* 关闭当前任务的 fd；成功返回 VFS_OK */
int fd_close(int fd);

/* fork：子表指针复用父描述（refs++，offset 共享，语义同 dup2 全表版） */
void fd_clone_table(struct task *dst, struct task *src);

/* 任务回收：逐项 close（引用归零才真正 vfs_close） */
void fd_table_cleanup(struct task *t);

/* oldfd 共享到 newfd（同描述、共享 offset）；成功返回 newfd，失败返回 -1 */
int fd_dup(int oldfd);
int fd_dup2(int oldfd, int newfd);

/* 引用计数式取得/释放 fd 表项（SCM_RIGHTS 等跨任务传递使用）。
 * fd_entry_ref 成功返回带一次额外引用的表项，失败返回 NULL。 */
fd_entry_t *fd_entry_ref(int fd);
void fd_entry_unref(fd_entry_t *e);

/* 把已经持有的一次引用移交进当前任务 fd 表；成功返回新 fd 并消费该引用，
 * 失败返回 -1（调用者仍需 fd_entry_unref）。 */
int fd_install_entry(fd_entry_t *e);

#endif
