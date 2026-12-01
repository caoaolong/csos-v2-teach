#ifndef CSOS_BOCHS_H
#define CSOS_BOCHS_H

struct boot_info;

void bochs_modeset(struct boot_info *boot);

void bochs_wait_vblank();

#endif /* CSOS_BOCHS_H */
