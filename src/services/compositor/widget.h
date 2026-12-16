#ifndef CSOS_COMP_WIDGET_H
#define CSOS_COMP_WIDGET_H

#include <stdint.h>
#include <unistd.h>
#include <errno.h>
#include <comp_ipc.h>

enum
{
    BTN_ICON_NONE = 0,
    BTN_ICON_TEXT,
    BTN_ICON_CLOSE,
    BTN_ICON_MIN,
    BTN_ICON_MAX,
    BTN_ICON_RESTORE,
    BTN_ICON_GEAR
};

enum
{
    BTN_STYLE_CAPTION = 0,
    BTN_STYLE_TASKBAR,
    BTN_STYLE_SETTINGS
};

enum
{
    BTN_STATE_IDLE = 0,
    BTN_STATE_HOVER,
    BTN_STATE_PRESSED,
    BTN_STATE_DISABLED
};

typedef struct cs_button cs_button_t;

struct cs_button
{
    comp_rect_t r;     /* 屏坐标 */
    const char *label; /* BTN_ICON_TEXT 用 */
    uint32_t base;     /* 面色基色 */
    uint32_t fg;       /* 图标/文字色 */
    uint8_t icon;
    uint8_t style;
    uint8_t state;
    uint8_t danger; /* 关闭类 */
    uint8_t muted;  /* 变暗但仍可交互 */

    /* 按钮操作 */
    void (*init)(cs_button_t *self, const comp_rect_t *r, uint8_t icon,
                 const char *label, uint8_t style);
    void (*set_state)(cs_button_t *self, int hover, int pressed, int disabled);
    void (*paint)(const cs_button_t *self);
    int (*hit)(const cs_button_t *self, uint32_t x, uint32_t y);
};

/* 构造按钮 */
void cs_button_init(cs_button_t *self, const comp_rect_t *r, uint8_t icon,
                    const char *label, uint8_t style);

#endif
