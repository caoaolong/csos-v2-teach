#ifndef CSOS_SYSCALL_H
#define CSOS_SYSCALL_H

#include <kernel/idt.h>

void init_syscall();

void handler_syscall(exception_frame_t *frame);

#endif /* CSOS_SYSCALL_H */