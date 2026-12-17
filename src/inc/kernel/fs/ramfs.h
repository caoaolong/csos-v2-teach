#ifndef CSOS_FS_RAMFS_H
#define CSOS_FS_RAMFS_H

#include <kernel/fs/vfs.h>
#include <kernel/spinlock.h>

#define RAMFS_DEF_CAP 512

typedef struct ramfs_node
{
    char name[VFS_NAME_MAX];
    uint8_t *data;
    uint64_t size;
    uint64_t cap;
    uint32_t is_dir;
    uint32_t is_link;
    uint32_t refs; /* 打开句柄 + 目录游标；>0 时禁止 rmdir */
    uint32_t mode;
    uint32_t uid;
    uint32_t gid;
    uint32_t ino;
    uint32_t nlink;
    uint64_t atime;
    uint64_t mtime;
    uint64_t ctime;
    struct ramfs_node *parent;
    struct ramfs_node *child;
    struct ramfs_node *sibling;
} ramfs_node_t;

typedef struct ramfs_sb
{
    spinlock_t lock;
    uint32_t next_ino;
    ramfs_node_t *root;
} ramfs_sb_t;

extern const fs_driver_t ramfs_driver;

#endif
