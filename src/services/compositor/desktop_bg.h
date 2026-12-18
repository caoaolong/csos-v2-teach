#ifndef CSOS_COMPOSITOR_DESKTOP_BG_H
#define CSOS_COMPOSITOR_DESKTOP_BG_H

#include <stdint.h>

/* 读取 /etc/desktop.cfg，加载背景图并按 cover 方式缩放到 width x height。
 * 成功返回 0（未配置 background 时也返回 0，但不启用壁纸）。 */
int desktop_bg_init(uint32_t width, uint32_t height);

/* 壁纸是否可用；可用时桌面绘制直接从 desktop_bg_pixels() 取满屏像素。 */
int desktop_bg_ready(void);

/* 返回 width*height 的 0xAARRGGBB 像素缓冲区，未启用时返回 NULL。 */
const uint32_t *desktop_bg_pixels(void);

void desktop_bg_free(void);

#endif
