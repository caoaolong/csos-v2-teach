#ifndef CSOS_FS_PIPE_H
#define CSOS_FS_PIPE_H

#include <kernel/fs/vfs.h>


typedef struct pipe_shared pipe_shared_t;

pipe_shared_t *pipe_shared_new(void);

/* 增/减持有；减到 0 即释放。 */
void pipe_shared_hold(pipe_shared_t *sh);
void pipe_shared_release(pipe_shared_t *sh);

vfs_file_t *pipe_make_file(pipe_shared_t *sh, int is_write,
                           vfs_mount_t *mnt, int flags);

/* 建一对匿名端点（读/写各一）：成功 0，失败 <0。 */
int pipe_create(vfs_file_t **r_out, vfs_file_t **w_out);

/* 阻塞等对端 open（见上）；仅 pipefs 用，匿名 pipe 不需要。 */
void pipe_wait_peer(pipe_shared_t *sh, int is_write);

extern const fs_driver_t pipe_driver;

#endif
