#ifndef CSOS_KBD_H
#define CSOS_KBD_H

#include <kernel/idt.h>
#include <kernel/apic/ioapic.h>

#define KBD_ISA_IRQ 1
#define KBD_VECTOR (IOAPIC_IRQ_BASE + KBD_ISA_IRQ)

/* 需在 init_ioapic 与 IDT 安装之后、sti 之前调用 */
void init_kbd();

void handler_kbd(exception_frame_t *frame);

/* 8042 输出缓冲统一排空：键盘与鼠标 IRQ 共用一个输出口，
 * 由这里按 status 的 AUX 位分派，避免两个 CPU 同时读造成字节错位。 */
void i8042_drain(void);

void init_kbd_dev();

void kbd_inject_key(uint16_t code, int press);

int64_t kbd_read_blocking(void *buf, uint64_t len);

#endif
