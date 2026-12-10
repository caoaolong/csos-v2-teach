#ifndef CSOS_KERNEL_FPU_H
#define CSOS_KERNEL_FPU_H

#include <stdint.h>

/* FXSAVE 区域大小（含 x87/SSE 寄存器与 MXCSR） */
#define FPU_STATE_SIZE 512

/* 当前 CPU 打开 SSE/FPU：
 * - CR0.EM=0、CR0.TS=0、CR0.MP=1
 * - CR4.OSFXSR=1、CR4.OSXMMEXCPT=1
 * - fninit + 默认 MXCSR，并记录默认状态供新任务使用 */
void init_fpu(void);

/* 把 state 填成“刚复位”的 FPU 状态 */
void fpu_state_init(void *state);

/* 保存/恢复一个任务的 FPU 状态（state 必须 16 字节对齐） */
void fpu_save(void *state);
void fpu_restore(const void *state);

#endif
