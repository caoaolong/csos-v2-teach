#ifndef CSOS_COMP_DESKTOP_H
#define CSOS_COMP_DESKTOP_H

#include "comp.h"
#include "desk_icon.h"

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

typedef struct desk_item desk_item_t;

typedef struct desk_item_ops
{
    const char *(*label)(const desk_item_t *self);
    const char *(*app)(const desk_item_t *self);
    void (*open)(const desk_item_t *self);
} desk_item_ops_t;

struct desk_item
{
    uint8_t kind;                   /* DESK_KIND_* */
    const cs_desk_icon_t *app_icon; /* 内置应用图标对象；非应用为 NULL */
    const desk_item_ops_t *ops;     /* 按类型分派的行为方法表 */
    char name[DESK_NAME_MAX];
    uint64_t size;
    int64_t mtime;
    int32_t x;
    int32_t y;
};

/* 桌面图标项对象方法 */
const char *desk_item_label(const desk_item_t *self);
const char *desk_item_app(const desk_item_t *self);
void desk_item_open(const desk_item_t *self);

typedef struct cs_desktop_icons cs_desktop_icons_t;

/* 桌面图标视图对象 */
struct cs_desktop_icons
{
    desk_item_t items[DESK_MAX_ITEMS];
    int count;
    uint8_t selected[DESK_MAX_ITEMS];
    int selected_index;

    int view_size;
    int sort_mode;
    int auto_arrange;
    int align_grid;
    int show_icons;

    int dragging;
    int32_t drag_mx0;
    int32_t drag_my0;
    int32_t drag_x0[DESK_MAX_ITEMS];
    int32_t drag_y0[DESK_MAX_ITEMS];

    int renaming;
    int rename_idx;
    char rename_buf[DESK_NAME_MAX];
    int rename_buf_len;
    int rename_shift;

    void (*reload)(cs_desktop_icons_t *self);
    void (*refresh)(cs_desktop_icons_t *self);
    int (*icon_count)(cs_desktop_icons_t *self);
    const cs_desk_icon_style_t *(*icon_style)(cs_desktop_icons_t *self);
    void (*icon_rect)(cs_desktop_icons_t *self, int n, comp_rect_t *r);
    int (*icon_at)(cs_desktop_icons_t *self, uint32_t x, uint32_t y);
    int (*icons_bbox)(cs_desktop_icons_t *self, comp_rect_t *r);
    int (*item_kind)(cs_desktop_icons_t *self, int n);
    int (*item_is_app)(cs_desktop_icons_t *self, int n);
    const char *(*item_app)(cs_desktop_icons_t *self, int n);
    const char *(*item_label)(cs_desktop_icons_t *self, int n);

    /* 获取当前被选中的桌面图标数量 */
    int (*selected_count)(cs_desktop_icons_t *self);
    /* 判断指定桌面图标是否被选中 */
    bool (*is_selected)(cs_desktop_icons_t *self, int n);
    /* 更改当前桌面的选中图标 */
    void (*select_one)(cs_desktop_icons_t *self, int n);
    /* 清除选中图标 */
    void (*clear_selection)(cs_desktop_icons_t *self);
    /* 获取本次框选到的桌面图标数量 */
    int (*select_band)(cs_desktop_icons_t *self, uint32_t x0, uint32_t y0,
                       uint32_t x1, uint32_t y1);
    /* 图标拖拽是否激活 */
    bool (*drag_active)(cs_desktop_icons_t *self);
    /* 开始图标拖拽 */
    int (*drag_start)(cs_desktop_icons_t *self, int anchor, uint32_t mx,
                      uint32_t my);
    /* 拖拽图标移动 */
    int (*drag_move)(cs_desktop_icons_t *self, uint32_t mx, uint32_t my);
    /* 结束图标拖拽 */
    void (*drag_end)(cs_desktop_icons_t *self);

    /* 打开桌面图标 */
    void (*open_item)(cs_desktop_icons_t *self, int n);
    /* 新建桌面图标 */
    int (*new_item)(cs_desktop_icons_t *self, int kind);
    /* 删除桌面图标 */
    int (*delete_item)(cs_desktop_icons_t *self, int n);

    /* 重命名桌面图标 */
    int (*rename_begin)(cs_desktop_icons_t *self, int n);
    int (*rename_active)(cs_desktop_icons_t *self);
    int (*rename_active_for)(cs_desktop_icons_t *self, int n);
    const char *(*rename_text)(cs_desktop_icons_t *self);
    int (*rename_len)(cs_desktop_icons_t *self);
    int (*rename_key)(cs_desktop_icons_t *self, uint16_t code, int value);
    int (*rename_text_cp)(cs_desktop_icons_t *self, uint32_t cp);
    int (*rename_commit)(cs_desktop_icons_t *self);
    void (*rename_cancel)(cs_desktop_icons_t *self);

    int (*get_icon_size)(cs_desktop_icons_t *self);
    int (*get_sort)(cs_desktop_icons_t *self);
    int (*get_auto_arrange)(cs_desktop_icons_t *self);
    int (*get_align_grid)(cs_desktop_icons_t *self);
    int (*get_show_icons)(cs_desktop_icons_t *self);
    void (*set_icon_size)(cs_desktop_icons_t *self, int size);
    void (*set_sort)(cs_desktop_icons_t *self, int sort);
    void (*toggle_auto_arrange)(cs_desktop_icons_t *self);
    void (*toggle_align_grid)(cs_desktop_icons_t *self);
    void (*toggle_show_icons)(cs_desktop_icons_t *self);
};

extern cs_desktop_icons_t g_desktop_icons;

void cs_desktop_icons_init();

#endif
