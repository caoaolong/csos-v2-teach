#ifndef CSOS_COMP_DESKTOP_H
#define CSOS_COMP_DESKTOP_H

#include "comp.h"

#define DESK_MAX_ITEMS 64
#define DESK_NAME_MAX 64

enum
{
    DESK_KIND_APP = 0,
    DESK_KIND_FOLDER,
    DESK_KIND_FILE
};

enum
{
    DESK_SORT_NAME = 0,
    DESK_SORT_SIZE,
    DESK_SORT_TYPE,
    DESK_SORT_DATE
};

enum
{
    DESK_SIZE_LARGE = 0,
    DESK_SIZE_MEDIUM = 1,
    DESK_SIZE_SMALL = 2
};

void desktop_init(void);
void desktop_reload(void);
void desktop_refresh(void);

int desktop_icon_count(void);
const cs_desk_icon_style_t *desktop_icon_style(void);
void desktop_icon_rect(int n, comp_rect_t *r);
int desktop_icon_at(uint32_t x, uint32_t y);
int desktop_icons_bbox(comp_rect_t *r);
int desktop_item_kind(int n);
int desktop_item_is_app(int n);
const char *desktop_item_app(int n);
const char *desktop_item_label(int n);

/* 选中态 */
int desktop_selected_count(void);
int desktop_is_selected(int n);
void desktop_select_one(int n);
void desktop_clear_selection(void);
int desktop_select_band(uint32_t x0, uint32_t y0, uint32_t x1, uint32_t y1);

/* 图标拖拽 */
int desktop_drag_active(void);
int desktop_drag_start(int anchor, uint32_t mx, uint32_t my);
int desktop_drag_move(uint32_t mx, uint32_t my);
void desktop_drag_end(void);

/* 打开/新建/删除/重命名 */
void desktop_open_item(int n);
int desktop_new_item(int kind);
int desktop_delete_item(int n);
int desktop_rename_begin(int n);
int desktop_rename_active(void);
int desktop_rename_active_for(int n);
const char *desktop_rename_text(void);
int desktop_rename_len(void);
int desktop_rename_key(uint16_t code, int value);
int desktop_rename_text_cp(uint32_t cp);
int desktop_rename_commit(void);
void desktop_rename_cancel(void);

/* 视图 / 排序 */
int desktop_get_icon_size(void);
int desktop_get_sort(void);
int desktop_get_auto_arrange(void);
int desktop_get_align_grid(void);
int desktop_get_show_icons(void);
void desktop_set_icon_size(int size);
void desktop_set_sort(int sort);
void desktop_toggle_auto_arrange(void);
void desktop_toggle_align_grid(void);
void desktop_toggle_show_icons(void);

#endif
