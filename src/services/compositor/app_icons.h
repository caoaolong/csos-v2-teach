#ifndef CSOS_COMPOSITOR_APP_ICONS_H
#define CSOS_COMPOSITOR_APP_ICONS_H

#include <stdint.h>

/* 桌面图标资源：一个文本文件同时保存调色板、图标像素和应用->图标映射。
 * 文件中的 GLYPH 尺寸必须与桌面统一图标规格一致。 */
#define APP_ICON_GLYPH_W 64u
#define APP_ICON_GLYPH_H 48u
#define APP_ICON_NAME_MAX 64
#define APP_ICON_APP_MAX 32
#define APP_ICON_MAX 8
#define APP_ICON_MAP_MAX 16

typedef struct cs_app_icon
{
    char name[APP_ICON_NAME_MAX];
    uint32_t pixels[APP_ICON_GLYPH_W * APP_ICON_GLYPH_H];
} cs_app_icon_t;

/* 加载图标资源文件；失败时仍可安全调用 lookup（返回 NULL）。 */
int app_icons_load(const char *path);
/* 按应用名查找图标；未知应用自动返回 DEFAULT 指定的默认图标。 */
const cs_app_icon_t *app_icons_lookup(const char *app);

#endif
