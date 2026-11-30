#ifndef CSOS_COMP_CURSOR_H
#define CSOS_COMP_CURSOR_H

/* 光标模块：当前形状、热点偏移绘制、按悬停位置选形。
 * 只依赖 comp.h 的窗口模型与 frame.h 的命中测试。 */

#include "comp.h"

/* 光标形状；形状表在 cursor.c，需要新形状时在此追加并登记 */
enum
{
    CURSOR_SHAPE_ARROW = 0, /* 默认：桌面/标题栏 */
    CURSOR_SHAPE_IBEAM,     /* 客户区文本 */
    CURSOR_SHAPE_HAND,      /* 可点击按钮（标题栏三钮/任务栏） */
    CURSOR_SHAPE_MOVE,      /* 拖拽窗口中 */
    CURSOR_SHAPE_EW,        /* 左右缩放 */
    CURSOR_SHAPE_NS,        /* 上下缩放 */
    CURSOR_SHAPE_NESW,      /* 左下-右上缩放 */
    CURSOR_SHAPE_NWSE,      /* 左上-右下缩放 */
    CURSOR_SHAPE_COUNT
};

void cursor_init(void);       /* 默认箭头，不可见 */
void cursor_update(void);     /* 按当前位置重选形状，变化则原地重画 */
void cursor_invalidate(void); /* 整屏重写后调用：保存区失效 */
void cursor_paint(uint32_t cx, uint32_t cy, int erase);

#endif /* CSOS_COMP_CURSOR_H */
