#ifndef CSOS_COMP_SWITCHER_H
#define CSOS_COMP_SWITCHER_H

#include "comp.h"

void switcher_open(int reverse);
void switcher_cycle(int reverse);
void switcher_commit(void);
void switcher_cancel(void);
int switcher_active(void);

int switcher_bounds(comp_rect_t *r);
void switcher_draw_overlay(uint32_t *dst, uint32_t stride, uint32_t width,
                           uint32_t height);

#endif
