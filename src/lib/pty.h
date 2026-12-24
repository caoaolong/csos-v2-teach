#ifndef CSOS_PTY_H
#define CSOS_PTY_H

#ifdef __cplusplus
extern "C" {
#endif

/* 创建伪终端对：fds[0]=master，fds[1]=slave；成功返回 0。 */
int pty_open(int fds[2]);

#ifdef __cplusplus
}
#endif

#endif
