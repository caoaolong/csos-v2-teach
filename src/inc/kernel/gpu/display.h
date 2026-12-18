#ifndef CSOS_GPU_DISPLAY_H
#define CSOS_GPU_DISPLAY_H

#include <stdint.h>

void display_set_ops(void (*wait_vblank)(void), void (*flush)(void),
                     void (*flush_rect)(uint32_t x, uint32_t y, uint32_t w,
                                        uint32_t h));
void display_wait_vblank(void);
void display_flush(void);
void display_flush_rect(uint32_t x, uint32_t y, uint32_t w, uint32_t h);

#endif
