#ifndef CSOS_WIDGET_PANEL_H
#define CSOS_WIDGET_PANEL_H


#include <stdint.h>

enum
{
    CW_PANEL_SQUARE = 0,
    CW_PANEL_ROUND = 2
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

#endif
