#ifndef CSOS_COMP_FRAME_H
#define CSOS_COMP_FRAME_H

#include "comp.h"
#include <widgets/button.h>

/* 窗框命中区域：frame_hit() 的返回值，标识光标压在窗口的哪一部分 */
#define FRAME_HIT_NONE 0       /* 未命中 */
#define FRAME_HIT_TITLE 1      /* 标题栏空白带：按住可拖拽移动窗口 */
#define FRAME_HIT_CLIENT 2     /* 客户区：鼠标事件转发给客户端 */
#define FRAME_HIT_CAPTION 3    /* 标题栏按钮上 */
#define FRAME_HIT_BORDER_L 4   /* 左边框：水平方向缩放抓取区 */
#define FRAME_HIT_BORDER_R 5   /* 右边框：水平方向缩放抓取区 */
#define FRAME_HIT_BORDER_B 6   /* 下边框：垂直方向缩放抓取区 */
#define FRAME_HIT_CORNER_TL 7  /* 左上角：水平+垂直对角缩放抓取区 */
#define FRAME_HIT_CORNER_TR 8  /* 右上角：水平+垂直对角缩放抓取区 */
#define FRAME_HIT_CORNER_BL 9  /* 左下角：水平+垂直对角缩放抓取区 */
#define FRAME_HIT_CORNER_BR 10 /* 右下角：水平+垂直对角缩放抓取区 */
/* 是否为可缩放区域 */
#define FRAME_HIT_IS_RESIZE(h) \
    ((h) >= FRAME_HIT_BORDER_L && (h) <= FRAME_HIT_CORNER_BR)

enum
{
    CAP_MIN = 0,
    CAP_MAX = 1,
    CAP_CLOSE = 2,
    CAP_NONE = -1
};

/* 第 id 个标题栏按钮的矩形（屏坐标）；窗太窄放不下时 w=h=0 */
/* 当前窗口圆角半径（最大化时为 0） */
uint32_t frame_radius(const cs_window_t *w);
/* 点是否在圆角窗口形状内部（用于命中测试/裁剪） */
int frame_contains_point(const cs_window_t *w, uint32_t x, uint32_t y);

void frame_caption_rect(cs_window_t *w, int id, comp_rect_t *r);

/* 组好一个按钮（几何 + 图标 + 状态），供绘制/命中复用 */
void frame_caption_button(cs_window_t *w, int id, cw_button_t *b);

/* 指针落在哪个标题栏按钮上：CAP_* 或 CAP_NONE */
int frame_caption_at(cs_window_t *w, uint32_t x, uint32_t y);

/* 窗框命中：FRAME_HIT_*；最小化/框外返回 NONE */
int frame_hit(cs_window_t *w, uint32_t x, uint32_t y);

/* 整框绘制（内部管理光标藏/显） */
void frame_paint(cs_window_t *w);

/* 只重画标题栏（含三按钮）：悬停反馈用，不碰客户区内容 */
void frame_paint_caption(cs_window_t *w);

void frame_hot_repaint(long old_sig, long new_sig);

long frame_hot_sig(void);

#endif
