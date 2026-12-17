#ifndef CSOS_COMPOSITOR_ICO_H
#define CSOS_COMPOSITOR_ICO_H

#include <stdint.h>

/* 解析 Windows .ico 文件并缩放到 target_w x target_h 图标画布。
 * 输出为 target_w * target_h 个 ARGB 像素（0 表示透明），按行优先。 */
int ico_load_file(const char *path, uint32_t *out, uint32_t target_w,
                  uint32_t target_h);

#endif
