#ifndef CSOS_COMP_IME_H
#define CSOS_COMP_IME_H

#include "comp.h"

void ime_init(int active);
int ime_active(void);
void ime_toggle(void);
void ime_cancel_composition(void);
int ime_composing(void);

/* 键盘事件入口：返回 1 表示事件已被输入法消费 */
int ime_on_key(uint16_t code, int value);

/* 候选框 overlay */
int ime_bounds(comp_rect_t *r);
void ime_draw_overlay(uint32_t *dst, uint32_t stride, uint32_t width,
                       uint32_t height);

#endif
