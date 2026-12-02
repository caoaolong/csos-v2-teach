#ifndef CSOS_BOCHS_H
#define CSOS_BOCHS_H

#include <stdint.h>

struct boot_info;

void bochs_modeset(struct boot_info *boot);

void bochs_wait_vblank();

/* 运行时切换分辨率（设置页用）：校验合法后重写 DISPI 并刷新
 * vmm 显存描述 + console 几何。成功 0；失败负 -E*（见 abi.h）。
 * 非 bochs 后端回 -ENODEV（virtio 另行实现）。 */
int bochs_set_mode(uint32_t w, uint32_t h);

#endif /* CSOS_BOCHS_H */
