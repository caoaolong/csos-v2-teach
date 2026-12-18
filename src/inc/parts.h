#ifndef CSOS_PARTS_H
#define CSOS_PARTS_H

#ifdef __cplusplus
extern "C" {
#endif

#include <stdint.h>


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

#ifdef __cplusplus
}
#endif

#endif
