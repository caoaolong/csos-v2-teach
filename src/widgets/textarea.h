#ifndef CSOS_WIDGET_TEXTAREA_H
#define CSOS_WIDGET_TEXTAREA_H


#include <stdint.h>
#include <stdbool.h>

/* ---- 多行文本域：调用方持有可编辑缓冲，组件负责绘制/光标/滚动/编辑 ----
 * buf/cap 为 NUL 结尾缓冲，cap 为总容量；len/cursor 为字节偏移。
 * 只存 '\n' 换行与可打印字节；不支持自动换行，超宽横向滚动。
 * top_line/left_col 由组件按光标位置自动维护，保证光标始终可见。 */
typedef struct cw_textarea
{
    uint32_t x;
    uint32_t y;
    uint32_t w;
    uint32_t h;
    char *buf;            /* 调用方持有，容量 cap（含结尾 NUL） */
    unsigned long cap;
    unsigned long len;    /* 当前字节数（不含 NUL） */
    unsigned long cursor; /* 光标字节偏移 0..len */
    unsigned long top_line; /* 首行可视行号 */
    uint32_t left_col;    /* 横向滚动掉的显示列数 */
    bool focused;
    bool muted;
    uint32_t fg;
    uint32_t fg_dim;
    uint32_t bg;
    uint32_t border;      /* 边框色，0=无边框 */
    uint32_t cursor_c;
    uint32_t sb_bg;       /* 滚动条轨道色 */
    uint32_t sb_fg;       /* 滚动条滑块色 */
    uint8_t cell_w;       /* 字体格宽（8*scale） */
    uint8_t cell_h;       /* 字体格高（16*scale） */
} cw_textarea_t;

void cw_textarea_init(cw_textarea_t *t, uint32_t x, uint32_t y, uint32_t w,
                      uint32_t h, char *buf, unsigned long cap,
                      uint8_t cell_w, uint8_t cell_h);
/* 替换全部文本（会规范化 CRLF/CR/Tab/控制字节），光标回到文档开头 */
void cw_textarea_set_text(cw_textarea_t *t, const char *s, unsigned long n);
void cw_textarea_clear(cw_textarea_t *t);
void cw_textarea_paint(cw_textarea_t *t);
int cw_textarea_hit(const cw_textarea_t *t, uint32_t px, uint32_t py);
/* 按窗口像素坐标放置光标（点击定位） */
void cw_textarea_set_cursor_at(cw_textarea_t *t, uint32_t px, uint32_t py);
/* 返回 1=已插入，0=已满或不可打印；接受可打印 ASCII、'\n'、'\t'（转 4 空格） */
int cw_textarea_putc(cw_textarea_t *t, char c);
void cw_textarea_backspace(cw_textarea_t *t);
void cw_textarea_delete(cw_textarea_t *t);
void cw_textarea_move_left(cw_textarea_t *t);
void cw_textarea_move_right(cw_textarea_t *t);
void cw_textarea_move_up(cw_textarea_t *t);
void cw_textarea_move_down(cw_textarea_t *t);
void cw_textarea_home(cw_textarea_t *t);
void cw_textarea_end(cw_textarea_t *t);
void cw_textarea_page_up(cw_textarea_t *t);
void cw_textarea_page_down(cw_textarea_t *t);
/* 光标位置：0-based 行号与显示列号 */
void cw_textarea_get_cursor(const cw_textarea_t *t, unsigned long *line,
                            unsigned long *col);
unsigned long cw_textarea_line_count(const cw_textarea_t *t);

#endif
