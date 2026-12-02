#ifndef CSOS_GPU_DISPLAY_H
#define CSOS_GPU_DISPLAY_H

void display_set_ops(void (*wait_vblank)(void), void (*flush)(void));
void display_wait_vblank(void);
void display_flush(void);

#endif
