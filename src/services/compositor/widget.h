#ifndef CSOS_COMP_WIDGET_H
#define CSOS_COMP_WIDGET_H

/* 全局按钮组件：compositor 内所有按钮（标题栏最小化/最大化/关闭、任务栏
 * 启动钮与窗口标签）共用同一套度量、绘制、命中与按压状态。
 *
 * 设计约束：
 *  - 无堆分配、无浮点：按钮是值类型，调用方在栈上现算现画；
 *  - 绘制不碰光标：调用方负责 cursor_paint 的藏/显纪律；
 *  - 状态由调用方每帧推导（hover=指针在内，pressed=已 arm），组件不存历史。 */

#include <stdint.h>
#include <unistd.h>
#include <errno.h>
#include <comp_ipc.h>

/* 图标类型 */
enum
{
    BTN_ICON_NONE = 0,
    BTN_ICON_TEXT,  /* 画 label 文本 */
    BTN_ICON_CLOSE, /* × */
    BTN_ICON_MIN,   /* 最小化：横线 */
    BTN_ICON_MAX,   /* 最大化：方框 */
    BTN_ICON_RESTORE /* 还原：双方框 */
};

/* 外观风格 */
enum
{
    BTN_STYLE_CAPTION = 0, /* 标题栏：无常态底，悬停浮起 */
    BTN_STYLE_TASKBAR      /* 任务栏：常驻面色 + 描边 */
};

/* 交互状态 */
enum
{
    BTN_STATE_IDLE = 0,
    BTN_STATE_HOVER,
    BTN_STATE_PRESSED,
    BTN_STATE_DISABLED
};

typedef struct button
{
    comp_rect_t r;     /* 屏坐标 */
    const char *label; /* BTN_ICON_TEXT 用，可为 NULL */
    uint32_t base;     /* 面色基色（标题栏取标题色，任务栏取按钮面色） */
    uint32_t fg;       /* 图标/文字色 */
    uint8_t icon;
    uint8_t style;
    uint8_t state;
    uint8_t danger; /* 关闭类：悬停转红 */
    uint8_t muted;  /* 变暗但仍可交互（最小化的任务栏标签） */
} button_t;

/* 初始化：base/fg 由调用方随后按上下文覆盖 */
void btn_init(button_t *b, const comp_rect_t *r, uint8_t icon,
              const char *label, uint8_t style);

/* 每帧由调用方推导状态；disabled 优先级最高 */
void btn_set_state(button_t *b, int hover, int pressed, int disabled);

/* 绘制（含圆角/描边/高光/图标/文字），不管理光标 */
void btn_paint(const button_t *b);

/* 命中：1=在内，0=不在 */
int btn_hit(const button_t *b, uint32_t x, uint32_t y);

#endif /* CSOS_COMP_WIDGET_H */
