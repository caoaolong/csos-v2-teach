#ifndef CSOS_SYS_SELECT_H
#define CSOS_SYS_SELECT_H

#include <stddef.h>
#include <sys/types.h>
#include <signal_abi.h>

#ifndef FD_SETSIZE
#define FD_SETSIZE 1024
#endif

typedef struct
{
    unsigned long __fds_bits[(FD_SETSIZE + 63) / 64];
} fd_set;

#define FD_ZERO(set) do { size_t __i; for (__i = 0; __i < sizeof((set)->__fds_bits) / sizeof(unsigned long); __i++) (set)->__fds_bits[__i] = 0; } while (0)
#define FD_SET(fd, set) do { int __d = (fd); if (__d >= 0 && __d < FD_SETSIZE) (set)->__fds_bits[__d / 64] |= (1UL << (__d % 64)); } while (0)
#define FD_CLR(fd, set) do { int __d = (fd); if (__d >= 0 && __d < FD_SETSIZE) (set)->__fds_bits[__d / 64] &= ~(1UL << (__d % 64)); } while (0)
#define FD_ISSET(fd, set) (((fd) >= 0 && (fd) < FD_SETSIZE) ? (((set)->__fds_bits[(fd) / 64] & (1UL << ((fd) % 64))) != 0) : 0)

struct timeval;
int select(int nfds, fd_set *readfds, fd_set *writefds, fd_set *exceptfds,
           struct timeval *timeout);

#endif
