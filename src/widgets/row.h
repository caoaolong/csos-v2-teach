#ifndef CSOS_WIDGET_ROW_H
#define CSOS_WIDGET_ROW_H


#include <stdint.h>
#include <stdbool.h>

enum
{
    CW_ROW_IDLE = 0,
    CW_ROW_HOVER,
    CW_ROW_SELECTED,
    CW_ROW_DISABLED
};

enum
{
    CW_ICON_NONE = 0,
    CW_ICON_FOLDER,
    CW_ICON_FILE,
    CW_ICON_DISK,
    CW_ICON_PC
};

typedef struct cw_row
{
    uint32_t x;
    uint32_t y;
    uint32_t w;
    uint32_t h;     /* 一行高（一般 = 字体格高） */
    const char *text; /* 主文本（名称） */
    const char *sub;  /* 右对齐辅助文本（大小），NULL=无 */
    uint32_t fg;      /* 常态前景 */
    uint32_t fg_sel;  /* 选中态前景 */
    uint32_t base_sel;   /* 选中行面色 */
    uint32_t base_hover; /* 悬停行面色 */
    uint32_t icon_c1; /* 图标主色 */
    uint32_t icon_c2; /* 图标辅色 */
    uint32_t icon_bg; /* 折角/圆角处露出的行面色 */
    uint8_t icon;
    uint8_t state;
    bool muted;      /* 变暗（仍可交互） */
    uint8_t cell_w;  /* 字体格宽（8*scale） */
    uint8_t cell_h;  /* 字体格高（16*scale）：图标垂直居中用 */
} cw_row_t;

void cw_row_init(cw_row_t *r, uint32_t x, uint32_t y, uint32_t w, uint32_t h,
                 uint8_t cell_w, uint8_t cell_h);
void cw_row_paint(const cw_row_t *r);
int cw_row_hit(const cw_row_t *r, uint32_t px, uint32_t py);

/* 单独画图标（explorer 侧栏/桌面复用）；bg 为图标所在行面色 */
void cw_icon_paint(uint32_t x, uint32_t y, uint8_t icon, uint32_t c1,
                   uint32_t c2, uint32_t bg, uint8_t cell_w, uint8_t cell_h);

/* 图标占位宽：图标 + 后随文本的排布起点用它对齐 */
uint32_t cw_icon_w(uint8_t icon, uint8_t cell_w);

#endif
