#pragma once

/* 活动光标：默认箭头。
 *
 * 点阵数据在 <gfx/cursors/arrow.h>（由 csos-png2c 从
 * C:\Windows\Cursors\aero_arrow.cur#4 转换而来）。
 * 这里保留旧宏名，compositor 现有代码无需改动即可继续使用。 */

#include <gfx/cursors/arrow.h>

#define CURSOR_WIDTH CURSOR_ARROW_WIDTH
#define CURSOR_HEIGHT CURSOR_ARROW_HEIGHT
#define CURSOR_FORMAT CURSOR_ARROW_FORMAT
#define CURSOR_HOTSPOT_X CURSOR_ARROW_HOTSPOT_X
#define CURSOR_HOTSPOT_Y CURSOR_ARROW_HOTSPOT_Y
#define CURSOR CURSOR_ARROW
