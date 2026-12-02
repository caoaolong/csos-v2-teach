#ifndef CSOS_VIRTIO_GPU_H
#define CSOS_VIRTIO_GPU_H

#include <stdint.h>

struct boot_info;

/* 两阶段初始化（显存要走 VMM 的 identity map，所以拆开）：
 *
 * reserve —— init_pmm 之后、init_vmm 之前调用。只在“没有其他显存”时
 *   认领设备（例如 -vga none；bochs/GOP 已有显存时不抢），分配一段
 *   连续物理页作线性后备缓冲，并改写 boot_info，让 VMM 建映射、
 *   控制台与 compositor 照旧按 boot_info 工作。
 *
 * start —— init_vmm 之后调用。映射 PCI MMIO，跑 virtio 握手、建控制队列、
 *   建 2D 资源并设为 scanout 0。失败只记日志：此时后备缓冲仍在，
 *   只是屏幕不会更新（无 -vga 时本来也没有别的显示）。
 *
 * 返回 0 表示认领成功。 */
int virtio_gpu_reserve(struct boot_info *boot);
void virtio_gpu_start(void);

/* 把后备缓冲整帧推给宿主（TRANSFER_TO_HOST_2D + RESOURCE_FLUSH）。
 * 未就绪时为空操作；命令在飞时直接跳过（只有一个命令缓冲）。 */
void virtio_gpu_flush(void);

/* 运行时切换分辨率（设置页用）：建新资源 → 挂新后备 → 切 scanout →
 * 更新 vmm/console 描述 → 释旧资源。成功 0；失败负 -E*；
 * 后端未就绪回 -ENODEV。 */
int virtio_gpu_set_mode(uint32_t w, uint32_t h);

#endif /* CSOS_VIRTIO_GPU_H */
