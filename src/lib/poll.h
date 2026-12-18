#ifndef CSOS_POLL_H
#define CSOS_POLL_H

#ifdef __cplusplus
extern "C" {
#endif

#include <stdint.h>
#include <abi.h>

struct pollfd
{
    int32_t fd;
    uint16_t events;
    uint16_t revents;
};

/* 等待一组 fd 就绪；timeout_ms < 0 表示无限等待，0 表示只检查一次。
 * 返回就绪 fd 数量，超时返回 0，出错返回 -1。 */
int poll(struct pollfd *fds, unsigned long nfds, int timeout_ms);

#ifdef __cplusplus
}
#endif

#endif
