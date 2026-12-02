#ifndef CSOS_PARTS_H
#define CSOS_PARTS_H

#include <stdint.h>

/* 分区表项（内核↔用户态共享布局）：供“此电脑”顶层列出每个磁盘分区。
 * fstype/mountpoint 为空串表示该分区当前未挂载（不可进入）。 */

#define CSOS_PART_NAME_MAX 16
#define CSOS_PART_FS_MAX 16
#define CSOS_PART_MP_MAX 64

typedef struct csos_part
{
    char name[CSOS_PART_NAME_MAX];     /* 如 "hd2p0" */
    uint64_t sectors;                 /* 512B 扇区数 */
    char fstype[CSOS_PART_FS_MAX];     /* 挂载的文件系统，""/未挂载 */
    char mountpoint[CSOS_PART_MP_MAX]; /* 挂载点，""/未挂载 */
} csos_part_t;

#endif /* CSOS_PARTS_H */
