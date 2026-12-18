#ifndef CSOS_KERNEL_POLL_H
#define CSOS_KERNEL_POLL_H

#include <stdint.h>

/* 唤醒所有阻塞在 poll() 上的任务（事件源在状态变化后调用）。 */
void poll_notify(void);

/* poll() 内部：取事件序号并阻塞直到事件/超时。 */
uint32_t poll_seq_snapshot(void);
int poll_wait_sleep(uint32_t seq, int timeout_ms);

#endif
