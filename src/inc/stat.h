#ifndef CSOS_STAT_H
#define CSOS_STAT_H

#ifdef __cplusplus
extern "C" {
#endif

#include <stdint.h>

/* csos_stat 为内核/用户共享 ABI，布局固定，内核按此直拷。 */
typedef struct csos_stat
{
    uint64_t size;
    uint64_t blocks;
    uint32_t is_dir;
    uint32_t mode;
    uint32_t ino;
    uint32_t nlink;
    uint32_t uid;
    uint32_t gid;
    int64_t atime_sec;
    int64_t mtime_sec;
    int64_t ctime_sec;
    uint32_t atime_ns;
    uint32_t mtime_ns;
    uint32_t ctime_ns;
    uint32_t _pad;
} csos_stat_t;

typedef struct csos_timespec
{
    int64_t tv_sec;
    int64_t tv_nsec;
} csos_timespec_t;

#define CSOS_UTIME_NOW 0x3fffffffu
#define CSOS_UTIME_OMIT 0x3ffffffeu
#define CSOS_AT_FDCWD (-100)
#define CSOS_AT_SYMLINK_NOFOLLOW 0x100

#ifdef __cplusplus
}
#endif

#endif
