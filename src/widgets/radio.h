#ifndef CSOS_WIDGET_RADIO_H
#define CSOS_WIDGET_RADIO_H


#include <stdint.h>
#include <stdbool.h>

/* ---- 单选框：圆环 + 选中圆点 + 文本 ----
 * 选择集语义由调用方维护（同一组里同时只置一个 checked）。
 * 焦点框仅是键盘焦点的视觉提示，不参与 checked。 */
typedef struct cw_radio
{
    uint32_t x;
    uint32_t y;
    uint32_t w;
    uint32_t h; /* 一行高（一般 = 字体格高） */
    const char *text; /* 选项文本 */
    bool checked; /* 1=选中 */
    bool focused; /* 1=键盘焦点（画焦点框） */
    uint32_t fg;     /* 文本常态色 */
    uint32_t ring;   /* 圆环色 */
    uint32_t dot;    /* 选中点色 */
    uint32_t bg;     /* 行底色（圆环镂空处透出） */
    uint32_t focus;  /* 焦点框色，0=不画 */
    uint8_t cell_w;  /* 字体格宽（8*scale） */
    uint8_t cell_h;  /* 字体格高（16*scale） */
} cw_radio_t;

void cw_radio_init(cw_radio_t *r, uint32_t x, uint32_t y, uint32_t w,
                   uint32_t h, uint8_t cell_w, uint8_t cell_h);
void cw_radio_paint(const cw_radio_t *r);
int cw_radio_hit(const cw_radio_t *r, uint32_t px, uint32_t py);

#endif
