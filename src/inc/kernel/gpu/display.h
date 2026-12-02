#ifndef CSOS_GPU_DISPLAY_H
#define CSOS_GPU_DISPLAY_H

/* 显示后端钩子：把“等垂直回扫 / 提交上屏”这两个可选动作抽象出来。
 * bochs（-vga std，MMIO 显存）只填 wait_vblank，flush 是空操作；
 * virtio-gpu 只填 flush（宿主拷贝，flush 本身就是整帧提交），没有回扫信号。
 * 未注册时两者都为空操作，GOP 直写路径不受影响。 */
void display_set_ops(void (*wait_vblank)(void), void (*flush)(void));
void display_wait_vblank(void);
void display_flush(void);

#endif /* CSOS_GPU_DISPLAY_H */
