#ifndef CSOS_PART_PART_H
#define CSOS_PART_PART_H

#include <stdint.h>

#define PART_NAME_MAX 16

void init_partitions();

int part_count();

int part_name(int idx, char *buf, uint32_t size);

/* 取分区扇区数（512B/扇区）；越界返回错误码 */
int part_sectors(int idx, uint64_t *out);

#endif /* CSOS_PART_PART_H */
