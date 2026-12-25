#ifndef CSOS_DEV_RANDOM_DEV_H
#define CSOS_DEV_RANDOM_DEV_H

#include <stdint.h>

void init_random_dev(void);
void kernel_random_bytes(void *buf, uint64_t len);

#endif
