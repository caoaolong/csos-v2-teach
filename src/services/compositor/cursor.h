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

void cursor_init(void);
void cursor_update(void);
void cursor_invalidate(void);
void cursor_paint(uint32_t cx, uint32_t cy, int erase);

#endif
