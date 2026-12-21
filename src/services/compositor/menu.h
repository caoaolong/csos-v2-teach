#ifndef CSOS_COMP_MENU_H
#define CSOS_COMP_MENU_H

#include "comp.h"

/* 菜单项标志 */
#define MENU_ITEM_DISABLED 0x01u
#define MENU_ITEM_SEP 0x02u
#define MENU_ITEM_CHECKED 0x04u

enum
{
    MENU_ICON_NONE = 0,
    MENU_ICON_VIEW,
    MENU_ICON_SORT,
    MENU_ICON_REFRESH,
    MENU_ICON_NEW,
    MENU_ICON_DISPLAY,
    MENU_ICON_PERSONALIZE,
    MENU_ICON_FOLDER,
    MENU_ICON_SHORTCUT,
    MENU_ICON_DOCUMENT,
    MENU_ICON_OPEN,
    MENU_ICON_PROPERTIES
};

enum
{
    MENU_CMD_NONE = 0,
    MENU_CMD_REFRESH,
    MENU_CMD_DISPLAY_SETTINGS,
    MENU_CMD_PERSONALIZE,
    MENU_CMD_OPEN_ICON,
    MENU_CMD_RENAME_ICON,
    MENU_CMD_DELETE_ICON,
    MENU_CMD_VIEW_LARGE,
    MENU_CMD_VIEW_MEDIUM,
    MENU_CMD_VIEW_SMALL,
    MENU_CMD_VIEW_AUTO_ARRANGE,
    MENU_CMD_VIEW_ALIGN_GRID,
    MENU_CMD_VIEW_SHOW_ICONS,
    MENU_CMD_SORT_NAME,
    MENU_CMD_SORT_SIZE,
    MENU_CMD_SORT_TYPE,
    MENU_CMD_SORT_DATE,
    MENU_CMD_NEW_FOLDER,
    MENU_CMD_NEW_SHORTCUT,
    MENU_CMD_NEW_DOCUMENT,
    MENU_CMD_PROPERTIES,
    MENU_CMD_TASKBAR_SETTINGS,
    MENU_CMD_SHOW_DESKTOP
};

typedef struct cs_menu cs_menu_t;

typedef struct cs_menu_item
{
    uint16_t label; /* i18n.h 的 STR_* 文本编号 */
    uint8_t icon;
    uint8_t flags;
    uint16_t cmd;
    const cs_menu_t *submenu;
} cs_menu_item_t;

struct cs_menu
{
    const cs_menu_item_t *items;
    int count;
    uint16_t min_w; /* 最小面板宽度（逻辑像素），0 按内容计算 */
};

void menu_open_desktop(uint32_t x, uint32_t y);
void menu_open_desktop_icon(uint32_t x, uint32_t y, int icon);
void menu_open_taskbar(uint32_t x, uint32_t y);
void menu_close(void);
int menu_is_open(void);

/* 鼠标/键盘事件：返回 1 表示事件已被菜单消费 */
int menu_on_button(uint16_t code, int value, uint32_t x, uint32_t y);
int menu_on_motion(uint32_t x, uint32_t y);
int menu_on_key(uint16_t code, int value);

/* 当前菜单在屏幕上的外接矩形（含阴影），供 present_frame 合成/恢复 */
int menu_bounds(comp_rect_t *r);
/* 将菜单层以 source-over 叠加到前台缓冲区 */
void menu_draw_overlay(uint32_t *dst, uint32_t stride, uint32_t width,
                       uint32_t height);

#endif
