#ifndef CSOS_VIRTIO_GPU_H
#define CSOS_VIRTIO_GPU_H

#include <stdint.h>

struct boot_info;

int virtio_gpu_reserve(struct boot_info *boot);
void virtio_gpu_start(void);

void virtio_gpu_flush(void);

int virtio_gpu_set_mode(uint32_t w, uint32_t h);

#endif
