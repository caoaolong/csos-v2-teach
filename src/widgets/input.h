#ifndef CSOS_WIDGET_INPUT_H
#define CSOS_WIDGET_INPUT_H


#include <stdint.h>
#include <stdbool.h>

/* ---- 单行输入框：边框 + 文本 + 光标 ----
 * 缓冲由调用方持有（buf/cap），组件只读写 [0, len)，永不越界；
 * 只收 ASCII 可打印字符（0x20~0x7E），中文等宽字符由调用方过滤。
 * 超长时自动横向滚动，保证光标可见。 */
typedef struct cw_input
{
    uint32_t x;
    uint32_t y;
    uint32_t w;
    uint32_t h; /* 一行高（一般 = 字体格高） */
    char *buf;  /* 调用方持有 */
    unsigned long cap; /* 含 NUL 的总容量 */
    unsigned long len; /* 当前字节数（不含 NUL） */
    unsigned long cursor; /* 光标字节偏移 0..len */
    bool focused; /* 1=键盘焦点（画光标） */
    bool muted;   /* 1=置灰（仍可聚焦查看，不建议编辑） */
    bool passwd;  /* 非 0 则回显 '*' */
    uint32_t fg;     /* 文本色 */
    uint32_t fg_dim;  /* 置灰文本色 */
    uint32_t bg;     /* 框内底色 */
    uint32_t border; /* 边框色，0=无边框 */
    uint32_t cursor_c; /* 光标色 */
    uint8_t cell_w;  /* 字体格宽（8*scale） */
    uint8_t cell_h;  /* 字体格高（16*scale） */
} cw_input_t;

void cw_input_init(cw_input_t *in, uint32_t x, uint32_t y, uint32_t w,
                   uint32_t h, char *buf, unsigned long cap,
                   uint8_t cell_w, uint8_t cell_h);
void cw_input_paint(const cw_input_t *in);
int cw_input_hit(const cw_input_t *in, uint32_t px, uint32_t py);
/* 返回 1=已接受，0=拒绝（满/不可打印）；调用方负责字符集过滤 */
int cw_input_putc(cw_input_t *in, char c);
void cw_input_backspace(cw_input_t *in); /* 删除光标前一字（UTF-8 感知） */
void cw_input_delete(cw_input_t *in);    /* 删除光标处一字（UTF-8 感知） */
void cw_input_move_left(cw_input_t *in);
void cw_input_move_right(cw_input_t *in);
void cw_input_clear(cw_input_t *in);

#endif
