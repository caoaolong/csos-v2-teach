#ifndef CSOS_COMP_FRAME_H
#define CSOS_COMP_FRAME_H

/* 窗框组件：标题栏几何、右上角按钮组、命中测试与整框绘制。
 * 只依赖 comp.h 的窗口模型与 widget.h 的按钮组件。 */

#include "comp.h"
#include "widget.h"

/* 命中结果 */
#define FRAME_HIT_NONE 0
#define FRAME_HIT_TITLE 1  /* 标题栏空白：拖拽移动 */
#define FRAME_HIT_CLIENT 2 /* 客户区 */
#define FRAME_HIT_CAPTION 3 /* 标题栏按钮（具体 id 用 frame_caption_at） */
/* 边框/角：拖拽缩放（最大化时不出现，见 frame_hit） */
#define FRAME_HIT_BORDER_L 4
#define FRAME_HIT_BORDER_R 5
#define FRAME_HIT_BORDER_B 6
#define FRAME_HIT_CORNER_TL 7
#define FRAME_HIT_CORNER_TR 8
#define FRAME_HIT_CORNER_BL 9
#define FRAME_HIT_CORNER_BR 10
/* 是否缩放命中（边框/角） */
#define FRAME_HIT_IS_RESIZE(h) \
    ((h) >= FRAME_HIT_BORDER_L && (h) <= FRAME_HIT_CORNER_BR)

/* 标题栏按钮 id */
enum
{
    CAP_MIN = 0,
    CAP_MAX = 1,
    CAP_CLOSE = 2,
    CAP_NONE = -1
};

/* 第 id 个标题栏按钮的矩形（屏坐标）；窗太窄放不下时 w=h=0 */
void frame_caption_rect(struct win *w, int id, comp_rect_t *r);

/* 组好一个按钮（几何 + 图标 + 状态），供绘制/命中复用 */
void frame_caption_button(struct win *w, int id, button_t *b);

/* 指针落在哪个标题栏按钮上：CAP_* 或 CAP_NONE */
int frame_caption_at(struct win *w, uint32_t x, uint32_t y);

/* 窗框命中：FRAME_HIT_*；最小化/框外返回 NONE */
int frame_hit(struct win *w, uint32_t x, uint32_t y);

/* 整框绘制（内部管理光标藏/显） */
void frame_paint(struct win *w);

/* 只重画标题栏（含三按钮）：悬停反馈用，不碰客户区内容 */
void frame_paint_caption(struct win *w);

/* 指针悬停目标变化时，按签名差异做定点重绘（标题栏/任务栏），
 * 不重铺桌面、不触发客户端重画 */
void frame_hot_repaint(long old_sig, long new_sig);

/* 当前指针下“可交互按钮”的签名，用于悬停变化时触发重绘。
 * 0=无；非 0 时同一位置稳定。 */
long frame_hot_sig(void);

#endif /* CSOS_COMP_FRAME_H */
