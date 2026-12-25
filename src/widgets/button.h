#ifndef CSOS_WIDGET_BUTTON_H
#define CSOS_WIDGET_BUTTON_H


#include <stdint.h>
#include <stdbool.h>

enum
{
    CW_BTN_ICON_NONE = 0,
    CW_BTN_ICON_TEXT,
    CW_BTN_ICON_CLOSE,
    CW_BTN_ICON_MIN,
    CW_BTN_ICON_MAX,
    CW_BTN_ICON_RESTORE,
    CW_BTN_ICON_GEAR
};

enum
{
    CW_BTN_STATE_IDLE = 0,
    CW_BTN_STATE_HOVER,
    CW_BTN_STATE_PRESSED,
    CW_BTN_STATE_DISABLED
};

enum
{
    CW_BTN_ALIGN_CENTER = 0,
    CW_BTN_ALIGN_LEFT
};

typedef struct cw_button
{
    uint32_t x;
    uint32_t y;
    uint32_t w;
    uint32_t h;
    const char *label; /* CW_BTN_ICON_TEXT 时显示 */

    /* 颜色：全部由调用方通过字段设置或覆盖 */
    uint32_t base;          /* 常态面色，0=不绘制底面（透明） */
    uint32_t base_hover;    /* 悬停面色 */
    uint32_t base_pressed;  /* 按下面色 */
    uint32_t base_disabled; /* 禁用面色 */
    uint32_t fg;            /* 常态前景色（文本/图标） */
    uint32_t fg_hover;      /* 悬停前景色 */
    uint32_t fg_pressed;    /* 按下前景色 */
    uint32_t fg_disabled;   /* 禁用/变暗前景色 */

    uint32_t radius;        /* 圆角半径（设备像素） */

    uint8_t icon;           /* CW_BTN_ICON_* */
    uint8_t state;          /* CW_BTN_STATE_* */
    uint8_t align;          /* CW_BTN_ALIGN_* */
    uint8_t muted;          /* 1=变暗但仍可交互 */

    /* 字体尺寸与缩放 */
    uint8_t cell_w;         /* 字体格宽（设备像素，通常为 8*scale） */
    uint8_t cell_h;         /* 字体格高（设备像素，通常为 16*scale） */
    uint8_t scale;          /* 图标/圆角/边距缩放倍数 */
} cw_button_t;

void cw_button_init(cw_button_t *b, uint32_t x, uint32_t y, uint32_t w,
                    uint32_t h, const char *label, uint8_t icon,
                    uint8_t cell_w, uint8_t cell_h, uint8_t scale);
void cw_button_set_state(cw_button_t *b, bool hover, bool pressed,
                         bool disabled);
void cw_button_paint(const cw_button_t *b);
int cw_button_hit(const cw_button_t *b, uint32_t px, uint32_t py);

#endif
