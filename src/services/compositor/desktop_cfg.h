#ifndef CSOS_COMPOSITOR_DESKTOP_CFG_H
#define CSOS_COMPOSITOR_DESKTOP_CFG_H

#include <stdint.h>

#define DESKTOP_BG_PATH_MAX 256

typedef enum desktop_bg_mode
{
    DESKTOP_BG_MODE_NONE = 0,
    DESKTOP_BG_MODE_COVER = 1
} desktop_bg_mode_t;

typedef struct desktop_cfg
{
    char background[DESKTOP_BG_PATH_MAX];
    desktop_bg_mode_t background_mode;
} desktop_cfg_t;

/* 解析 desktop.cfg：
 *   background="/path/to/image.jpg",cover
 * 空行和 # 开头的行会被忽略；未知键忽略。
 * 成功返回 0；文件/语法/模式错误返回 -1。 */
int desktop_cfg_load(const char *path, desktop_cfg_t *cfg);

#endif
