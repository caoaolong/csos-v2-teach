#ifndef CSOS_FS_PTY_H
#define CSOS_FS_PTY_H

#include <kernel/fs/vfs.h>

/* 创建一对伪终端端点（master/slave）；成功返回 VFS_OK。 */
int pty_create(vfs_file_t **master_out, vfs_file_t **slave_out);

extern const fs_driver_t pty_driver;

#endif
