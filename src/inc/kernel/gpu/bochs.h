#ifndef CSOS_BOCHS_H
#define CSOS_BOCHS_H

#include <stdint.h>

struct boot_info;

void bochs_modeset(struct boot_info *boot);

void bochs_wait_vblank();

int bochs_set_mode(uint32_t w, uint32_t h);

#endif
