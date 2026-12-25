#ifndef CSOS_SYS_TYPES_H
#define CSOS_SYS_TYPES_H

#ifdef __cplusplus
extern "C" {
#endif

#include <stddef.h>

typedef char *caddr_t;

typedef long ssize_t;
typedef long off_t;
typedef long pid_t;
typedef unsigned long ino_t;
typedef unsigned long dev_t;
typedef unsigned long nlink_t;
typedef unsigned int mode_t;
typedef unsigned int uid_t;
typedef unsigned int gid_t;
typedef long time_t;
typedef long clock_t;
typedef int clockid_t;
typedef long blksize_t;
typedef long blkcnt_t;
typedef unsigned int useconds_t;
typedef long suseconds_t;
typedef int id_t;
typedef unsigned long fsblkcnt_t;
typedef unsigned long fsfilcnt_t;
typedef unsigned long pthread_t;

#ifdef __cplusplus
}
#endif

#endif
