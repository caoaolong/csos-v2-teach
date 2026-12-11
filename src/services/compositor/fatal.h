#ifndef CSOS_COMP_FATAL_H
#define CSOS_COMP_FATAL_H

/* 用户态致命错误阻断：交还帧缓冲让内核 console 显示错误，然后永久 sleep。
 * 内核、网络与其他任务不受影响；compositor 进程不会退出，INIT 也不会重启它。 */
void comp_fatal(const char *reason) __attribute__((noreturn));

#endif
