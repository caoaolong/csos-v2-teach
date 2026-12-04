#ifndef CSOS_SMP_H
#define CSOS_SMP_H

#define SMP_TRAMPOLINE_PHYS 0x8000ULL

/* BSP：INIT-SIPI 拉起 MADT 中其余 CPU；AP 仅打印后 hlt */
void init_smp();

void ap_main();

#endif
