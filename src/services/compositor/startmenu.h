#ifndef CSOS_COMP_STARTMENU_H
#define CSOS_COMP_STARTMENU_H

#include "comp.h"

void startmenu_open(void);
void startmenu_close(void);
void startmenu_toggle(void);
int startmenu_active(void);
int startmenu_text_cp(uint32_t cp);

int startmenu_on_click(uint32_t x, uint32_t y);
int startmenu_on_motion(uint32_t x, uint32_t y);
int startmenu_on_key(uint16_t code, int value);

int startmenu_bounds(comp_rect_t *r);
void startmenu_draw_overlay(uint32_t *dst, uint32_t stride, uint32_t width,
                            uint32_t height);

#endif
