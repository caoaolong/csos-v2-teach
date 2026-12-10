#ifndef CSOS_WIDGET_SIDEBAR_H
#define CSOS_WIDGET_SIDEBAR_H


#include <stdint.h>

/* ---- 侧栏布局（master-detail）：左侧选项列表 + 右侧主面板 ----
 * 通用基础组件：调用方只给选项文本（+可选图标），组件负责
 * 侧栏绘制（选中/悬停态复用 cw_row）、命中判定，并算出主面板区
 * 留给调用方画详情。面板背景调用方自己画（一般先整屏填底色）。
 * cw_sidebar_hit 返回：>=0 选项序号；-1 落在主面板（含分隔线）；
 * -2 落在布局区之外。 */
typedef struct cw_sidebar
{
    uint32_t x;
    uint32_t y;
    uint32_t w;
    uint32_t h; /* 整个布局区 */
    uint32_t side_w; /* 侧栏宽（像素） */
    const char *const *items; /* 选项文本，调用方持有 */
    const uint8_t *icons;     /* 每项图标，可为 NULL（全 CW_ICON_NONE） */
    unsigned long nitems;
    long sel;   /* 当前选中 */
    long hover; /* 悬停，-1=无 */
    uint32_t side_bg;  /* 侧栏底 */
    uint32_t divider;  /* 分隔线色 */
    uint32_t fg;       /* 选项常态前景 */
    uint32_t fg_sel;   /* 选项选中前景 */
    uint32_t base_sel; /* 选中项底色 */
    uint32_t base_hover; /* 悬停项底色 */
    uint32_t icon_c1;  /* 选项图标主色（各行统一） */
    uint32_t icon_c2;  /* 选项图标辅色 */
    uint8_t cell_w; /* 字体格宽（8*scale） */
    uint8_t cell_h; /* 字体格高（16*scale）：选项行高 */
    /* 输出：主面板区（init 时算好） */
    uint32_t pane_x;
    uint32_t pane_y;
    uint32_t pane_w;
    uint32_t pane_h;
} cw_sidebar_t;

void cw_sidebar_init(cw_sidebar_t *sb, uint32_t x, uint32_t y, uint32_t w,
                     uint32_t h, uint32_t side_w, uint8_t cell_w,
                     uint8_t cell_h);
void cw_sidebar_paint(const cw_sidebar_t *sb);
long cw_sidebar_hit(const cw_sidebar_t *sb, uint32_t px, uint32_t py);
/* 分隔条几何（x/宽，像素）；无侧栏时宽为 0 */
void cw_sidebar_divider(const cw_sidebar_t *sb, uint32_t *x, uint32_t *w);
/* 分隔条命中：grab 为左右各放宽的像素数（分隔条太细，直接点中难） */
int cw_sidebar_div_hit(const cw_sidebar_t *sb, uint32_t px, uint32_t py,
                       uint32_t grab);

#endif
