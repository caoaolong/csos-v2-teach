#ifndef CSOS_COMP_CALENDAR_H
#define CSOS_COMP_CALENDAR_H

#include "comp.h"

int calendar_active(void);
void calendar_open(void);
void calendar_close(void);
void calendar_toggle(void);

int calendar_on_click(uint32_t x, uint32_t y);
int calendar_on_motion(uint32_t x, uint32_t y);
int calendar_on_key(uint16_t code, int value);
void calendar_tick(void);

int calendar_bounds(comp_rect_t *r);
void calendar_draw_overlay(uint32_t *dst, uint32_t stride, uint32_t width,
                           uint32_t height);

#endif
