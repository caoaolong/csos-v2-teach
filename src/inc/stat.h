#ifndef CSOS_STAT_H
#define CSOS_STAT_H

#include <stdint.h>

/* 与 SYS_STAT 一一对应：size/is_dir 双字段，布局固定 16 字节，内核按此直写 */
typedef struct csos_stat
{
    uint64_t size;
    uint32_t is_dir;
    uint32_t pad;
} csos_stat_t;

#endif
