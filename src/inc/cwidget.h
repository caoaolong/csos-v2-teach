#ifndef CSOS_CWIDGET_H
#define CSOS_CWIDGET_H

/* 客户端通用组件库（与 compositor 的 widget.h/Button 同一套设计约束）：
 *  - 无堆分配、无浮点：组件是值类型，调用方在栈上现算现画；
 *  - 状态由调用方每帧推导（hover=指针在内），组件不存历史；
 *  - 绘制不碰光标：光标由 compositor 管理，客户端无需藏显。
 *
 * 与 Button 的差别：客户端只能经 FILL/TEXT 两个 IPC 原语上屏，所以
 * 本库把一切绘制收敛为宿主程序提供的 cw_fill/cw_text（链接期绑定，
 * 各客户端用自己的 send_fill/send_text 实现）。
 * 归档在 libc.a：不引用本库符号的程序不会拉入 cwidget.o，零成本。 */

#include <stdint.h>

/* ---- 宿主契约：每个用组件库的程序必须提供 ---- */
void cw_fill(uint32_t x, uint32_t y, uint32_t w, uint32_t h, uint32_t color);
void cw_text(uint32_t x, uint32_t y, uint32_t color,
             const char *s, unsigned long n);

/* ---- Panel 背景面板 ----
 * 工具栏/侧栏/状态栏的背景原语：面色 + 1px 描边 + 顶边高光；
 * round>0 时用 surround 色切出阶梯圆角（FILL 只有矩形，
 * 圆角 = 在四角补宿主背景色的小方块）。 */
enum
{
    CW_PANEL_SQUARE = 0,
    CW_PANEL_ROUND = 2 /* 圆角半径（像素，随 cell 缩放） */
};

typedef struct cw_panel
{
    uint32_t x;
    uint32_t y;
    uint32_t w;
    uint32_t h;
    uint32_t base;     /* 面色 */
    uint32_t border;   /* 描边色 */
    uint32_t hi;       /* 顶边高光色，0=无 */
    uint32_t surround; /* 圆角处露出的外围色 */
    uint8_t round;     /* CW_PANEL_SQUARE / CW_PANEL_ROUND */
    uint8_t cell;      /* 字体格宽（8*scale）：圆角步进随字号缩放 */
} cw_panel_t;

void cw_panel_init(cw_panel_t *p, uint32_t x, uint32_t y, uint32_t w,
                   uint32_t h, uint32_t cell);
void cw_panel_paint(const cw_panel_t *p);

/* ---- ListRow 列表行 ----
 * 行背景（常态/悬停/选中） + 图标 + 主文本 + 右对齐辅助文本。
 * text/sub 只在 paint 时读取，调用方保证绘制期间有效。 */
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
    CW_ICON_FOLDER, /* 文件夹：c1 体 + c2 标签页 */
    CW_ICON_FILE,   /* 文件页：c1 页 + c2 折角，bg 切角 */
    CW_ICON_DISK,   /* 磁盘：c1 体 + c2 指示灯 */
    CW_ICON_PC      /* 显示器：c1 框 + c2 屏 */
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
    uint8_t muted;   /* 变暗（仍可交互） */
    uint8_t cell_w;  /* 字体格宽（8*scale） */
    uint8_t cell_h;  /* 字体格高（16*scale）：图标垂直居中用 */
} cw_row_t;

void cw_row_init(cw_row_t *r, uint32_t x, uint32_t y, uint32_t w, uint32_t h,
                 uint8_t cell_w, uint8_t cell_h);
void cw_row_paint(const cw_row_t *r);
int cw_row_hit(const cw_row_t *r, uint32_t px, uint32_t py);

/* 单独画图标（fm 侧栏/桌面复用）；bg 为图标所在行面色 */
void cw_icon_paint(uint32_t x, uint32_t y, uint8_t icon, uint32_t c1,
                   uint32_t c2, uint32_t bg, uint8_t cell_w, uint8_t cell_h);

/* 图标占位宽：图标 + 后随文本的排布起点用它对齐 */
uint32_t cw_icon_w(uint8_t icon, uint8_t cell_w);

#endif /* CSOS_CWIDGET_H */
