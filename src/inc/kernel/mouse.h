#ifndef CSOS_MOUSE_H
#define CSOS_MOUSE_H

#include <kernel/idt.h>
#include <kernel/apic/ioapic.h>

#define MOUSE_ISA_IRQ 12
#define MOUSE_VECTOR (IOAPIC_IRQ_BASE + MOUSE_ISA_IRQ)

/* 需在 init_kbd 之后调用（复用 8042 初始化，打开第二端口并接鼠标中断） */
void init_mouse();

void handler_mouse(exception_frame_t *frame);

/* 由 i8042 排空逻辑调用：解析一个 AUX（鼠标）数据字节 */
void mouse_handle_byte(uint8_t b);

void init_mouse_dev();

#endif
