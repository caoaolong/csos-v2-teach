#ifndef CSOS_FS_VFS_H
#define CSOS_FS_VFS_H

#include <stdint.h>
#include <stddef.h>

#define VFS_OK 0
#define VFS_ERR_INVAL -3
#define VFS_ERR_NOMEM -4
#define VFS_ERR_NOENT -5
#define VFS_ERR_EXIST -6
#define VFS_ERR_NODEV -7
#define VFS_ERR_NOTDIR -8
#define VFS_ERR_ISDIR -9
#define VFS_ERR_NOSPC -10
#define VFS_ERR_NOTSUP -11
#define VFS_ERR_BUSY -12
#define VFS_ERR_NOTEMPTY -13
#define VFS_ERR_RANGE -14
#define VFS_ERR_AGAIN -15

#define VFS_O_RDONLY 0x00
#define VFS_O_WRONLY 0x01
#define VFS_O_RDWR 0x02
#define VFS_O_CREAT 0x40
#define VFS_O_TRUNC 0x200
#define VFS_O_APPEND 0x400
#define VFS_O_NONBLOCK 0x800
#define VFS_O_DIRECTORY 0x1000

#define VFS_SEEK_SET 0
#define VFS_SEEK_CUR 1
#define VFS_SEEK_END 2

#define VFS_PATH_MAX 256
#define VFS_NAME_MAX 64
#define VFS_MAX_DRIVERS 8
#define VFS_MAX_MOUNTS 8

typedef struct vfs_mount vfs_mount_t;
typedef struct vfs_file vfs_file_t;
typedef struct vfs_dir vfs_dir_t;

typedef struct vfs_dirent
{
    char name[VFS_NAME_MAX];
    uint32_t is_dir;
    uint64_t size;
} vfs_dirent_t;

typedef struct fs_driver
{
    const char *name;
    int (*mount)(vfs_mount_t *m, const char *dev);
    int (*unmount)(vfs_mount_t *m);
    int (*open)(vfs_mount_t *m, const char *rel, int flags, vfs_file_t *f);
    int (*close)(vfs_file_t *f);
    int64_t (*read)(vfs_file_t *f, void *buf, uint64_t len);
    int64_t (*write)(vfs_file_t *f, const void *buf, uint64_t len);
    int64_t (*seek)(vfs_file_t *f, int64_t off, int whence);
    int (*truncate)(vfs_file_t *f, uint64_t len);
    int (*stat)(vfs_mount_t *m, const char *rel, uint64_t *size_out, uint32_t *is_dir_out);
    int (*mkdir)(vfs_mount_t *m, const char *rel);
    int (*rmdir)(vfs_mount_t *m, const char *rel);
    /* 删普通文件 / 改名（含跨目录移动）：两者都作用在同一挂载点内。
     * NULL=不支持，vfs 层统一回 VFS_ERR_NOTSUP */
    int (*unlink)(vfs_mount_t *m, const char *rel);
    int (*rename)(vfs_mount_t *m, const char *from, const char *to);
    int (*mkfifo)(vfs_mount_t *m, const char *rel); /* 建命名管道；NULL=不支持 */
    int (*opendir)(vfs_mount_t *m, const char *rel, vfs_dir_t *d);
    int (*readdir)(vfs_dir_t *d, vfs_dirent_t *out);
    int (*closedir)(vfs_dir_t *d);
} fs_driver_t;

struct vfs_file
{
    vfs_mount_t *mnt;
    const fs_driver_t *drv;
    uint64_t pos;
    int flags;
    uint32_t is_dir;
    uint64_t size; /* open 时快照，seek END 用；读写后由驱动回写 */
    void *priv;    /* 各 FS 的 inode/簇号等，vfs.c 不解释 */
};

struct vfs_dir
{
    vfs_mount_t *mnt;
    const fs_driver_t *drv;
    void *priv;
    void *pos;
    /* 挂载点合并：底层驱动读尽后，继续吐出 base_path 的直系挂载子项。
     * mount_scan<0=底层未读完；否则为下一个待查的挂载槽位。 */
    char base_path[VFS_PATH_MAX];
    int mount_scan;
};

struct vfs_mount
{
    int used;
    uint32_t open_count; /* 未关闭的文件/目录句柄数，>0 时禁止 unmount */
    char mountpoint[VFS_PATH_MAX];
    const fs_driver_t *drv;
    void *priv; /* 各 FS 的 superblock，vfs.c 不解释 */
    char dev[VFS_PATH_MAX];
};

/* Facade：全局唯一入口，具体 FS 可插拔 */
void init_vfs();
int vfs_register_driver(const fs_driver_t *drv);
int vfs_mount(const char *fs_name, const char *mountpoint, const char *dev);
int vfs_unmount(const char *mountpoint);

int vfs_open(const char *path, int flags, vfs_file_t **out);
int vfs_close(vfs_file_t *f);
int64_t vfs_read(vfs_file_t *f, void *buf, uint64_t len);
int64_t vfs_write(vfs_file_t *f, const void *buf, uint64_t len);
int64_t vfs_seek(vfs_file_t *f, int64_t off, int whence);
int vfs_truncate(const char *path, uint64_t len);
int vfs_ftruncate(vfs_file_t *f, uint64_t len);
int vfs_stat(const char *path, uint64_t *size_out, uint32_t *is_dir_out);

int vfs_mkdir(const char *path);
int vfs_rmdir(const char *path);
int vfs_unlink(const char *path);
/* 改名/移动：两个路径必须落在同一挂载点（跨设备回 VFS_ERR_NOTSUP） */
int vfs_rename(const char *from, const char *to);
int vfs_mkfifo(const char *path);
int vfs_opendir(const char *path, vfs_dir_t **out);
int vfs_readdir(vfs_dir_t *d, vfs_dirent_t *out);
int vfs_closedir(vfs_dir_t *d);

int vfs_chdir(const char *path);
int vfs_getcwd(char *buf, uint32_t size);

/* 按设备名查挂载点：命中回 0 并填 mountpoint/fstype；未挂载回错误码 */
int vfs_mount_lookup(const char *dev, char *mp_out, uint32_t mp_size,
                     char *fs_out, uint32_t fs_size);

#endif
