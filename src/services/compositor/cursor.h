#ifndef CSOS_COMP_CURSOR_H
#define CSOS_COMP_CURSOR_H


#include "comp.h"

enum
{
    CURSOR_SHAPE_ARROW = 0,
    CURSOR_SHAPE_IBEAM,
    CURSOR_SHAPE_HAND,
    CURSOR_SHAPE_MOVE,
    CURSOR_SHAPE_EW,
    CURSOR_SHAPE_NS,
    CURSOR_SHAPE_NESW,
    CURSOR_SHAPE_NWSE,
    CURSOR_SHAPE_COUNT
};

void cursor_init();
void cursor_update();
void cursor_invalidate();
/* 把当前光标叠加到目标缓冲区（不修改场景缓冲区） */
void cursor_overlay(uint32_t *dst, uint32_t stride, uint32_t width,
                    uint32_t height, uint32_t cx, uint32_t cy);
void cursor_current_rect(comp_rect_t *out);

#endif
