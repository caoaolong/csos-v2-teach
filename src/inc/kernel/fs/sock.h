#ifndef CSOS_FS_SOCK_H
#define CSOS_FS_SOCK_H

#include <kernel/fs/vfs.h>

int sockpair_create(vfs_file_t **a, vfs_file_t **b, int flags);

/* 命名监听服务：名字是内核表里的字符串（不依赖 VFS）。 */
int sock_socket(int flags, vfs_file_t **out);
int sock_bind(vfs_file_t *f, const char *name);
int sock_listen(vfs_file_t *f, int backlog);
int sock_accept(vfs_file_t *f, vfs_file_t **out);
int sock_connect(vfs_file_t *f, const char *name);

extern const fs_driver_t sock_driver;

#endif
