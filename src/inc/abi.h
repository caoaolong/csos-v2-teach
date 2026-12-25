#ifndef CSOS_ABI_H
#define CSOS_ABI_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif


#define SYSCALL_TRAP_VECTOR 0x80
#define SYS_WRITE 1
#define SYS_EXIT 2
#define SYS_SLEEP 3
#define SYS_READ 4
#define SYS_OPEN 5
#define SYS_CLOSE 6
#define SYS_DUP2 7
#define SYS_LSEEK 8
#define SYS_EXECVE 9
#define SYS_FORK 10
#define SYS_WAIT 11
#define SYS_GETPID 12
#define SYS_GETPPID 13
#define SYS_BRK 14
#define SYS_PIPE 15
#define SYS_MKFIFO 16
#define SYS_FBMAP 17
#define SYS_FBCTL 18
#define SYS_CHDIR 19
#define SYS_GETCWD 20
#define SYS_GETDENTS 21
#define SYS_PARTS 22
#define SYS_MODESET 23
#define SYS_UNLINK 24
#define SYS_RENAME 25
#define SYS_MKDIR 26
#define SYS_RMDIR 27
#define SYS_STAT 28
#define SYS_ARP_LOOKUP 29
#define SYS_ARP_TABLE 30
#define SYS_ICMP_PING 31
#define SYS_NETCFG_GET 32
#define SYS_NETCFG_SET 33
#define SYS_SOCKETPAIR 34
#define SYS_SOCKET 35
#define SYS_BIND 36
#define SYS_LISTEN 37
#define SYS_ACCEPT 38
#define SYS_CONNECT 39
/* 40 曾用于自定义 udp_bind，标准 bind(fd, sockaddr*, len) 复用 SYS_BIND。 */
#define SYS_SENDTO 41
#define SYS_RECVFROM 42
#define SYS_MMAP 43
#define SYS_MUNMAP 44
#define SYS_TIME_MS 45
#define SYS_DUP 46
#define SYS_YIELD 47
#define SYS_SHUTDOWN 48
#define SYS_NETDEV_INFO 49
#define SYS_DHCP_INFO 50
#define SYS_NETSTAT_TCP 51
#define SYS_NETSTAT_UDP 52
#define SYS_TRUNCATE 53
#define SYS_FTRUNCATE 54
#define SYS_FSYNC 55
#define SYS_SYNC 56
#define SYS_CHMOD 57
#define SYS_FCHMOD 58
#define SYS_UTIMENSAT 59
#define SYS_READLINK 60
#define SYS_SYMLINK 61
#define SYS_FSTAT 62
#define SYS_FUTIMENS 63
#define SYS_POLL 64
#define SYS_WALLTIME 65
#define SYS_POWER 66
#define SYS_OPENPTY 67
#define SYS_ISATTY 68
#define SYS_KILL 69
#define SYS_SIGACTION 70
#define SYS_SIGPROCMASK 71
#define SYS_SIGRETURN 72
#define SYS_HWINFO 73
#define SYS_ALARM 74
#define SYS_PAUSE 75
#define SYS_SIGPENDING 76
#define SYS_SETPGID 77
#define SYS_GETPGID 78
#define SYS_GETPGRP 79
#define SYS_SETSID 80
#define SYS_GETSID 81
#define SYS_IOCTL 82
#define SYS_FCNTL 83
#define SYS_GETSOCKNAME 84
#define SYS_GETPEERNAME 85
#define SYS_SENDMSG 86
#define SYS_RECVMSG 87
#define SYS_GETUID 88
#define SYS_GETEUID 89
#define SYS_GETGID 90
#define SYS_GETEGID 91
#define SYS_GETRESUID 92
#define SYS_GETRESGID 93
#define SYS_SETUID 94
#define SYS_SETGID 95
#define SYS_SETEUID 96
#define SYS_SETEGID 97
#define SYS_SETREUID 98
#define SYS_SETREGID 99
#define SYS_SETRESUID 100
#define SYS_SETRESGID 101
#define SYS_SETGROUPS 102
#define SYS_GETGROUPS 103
#define SYS_CHROOT 104
#define SYS_UMASK 105
#define SYS_ACCESS 106
#define SYS_CHOWN 107
#define SYS_FCHOWN 108

#ifndef NGROUPS_MAX
#define NGROUPS_MAX 32
#endif

#define HWINFO_CAP_BATTERY 0x01u

#define POLLIN 0x0001
#define POLLPRI 0x0002
#define POLLOUT 0x0004
#define POLLERR 0x0008
#define POLLHUP 0x0010
#define POLLNVAL 0x0020

typedef struct csos_pollfd
{
    int32_t fd;
    uint16_t events;
    uint16_t revents;
} csos_pollfd_t;

#define FB_RELEASE 0
#define FB_ACQUIRE 1
#define FB_WAIT_VBLANK 2
#define FB_FLUSH 3
#define FB_FLUSH_RECT 4

#define STDIN_FILENO 0
#define STDOUT_FILENO 1
#define STDERR_FILENO 2

#define O_RDONLY 0x00
#define O_WRONLY 0x01
#define O_RDWR 0x02
#define O_CREAT 0x40
#define O_TRUNC 0x200
#define O_APPEND 0x400
#define O_NONBLOCK 0x800
#define O_DIRECTORY 0x1000

#define AF_UNIX 1
#define AF_INET 2
#define SOCK_STREAM 1
#define SOCK_SEQPACKET 5
#define SOCK_DGRAM 2
#define SOCK_NONBLOCK 0x800

#define SEEK_SET 0
#define SEEK_CUR 1
#define SEEK_END 2

#define EINTR 4
#define ENOENT 2
#define ESRCH 3
#define EPERM 1
#define EACCES 13
#define ENOTTY 25
#define EINVAL 22
#define EFAULT 14
#define ENOMEM 12
#define EEXIST 17
#define ECHILD 10
#define EBADF 9
#define EMFILE 24
#define EAGAIN 11
#define EPIPE 32
#define ENOTDIR 20
#define EISDIR 21
#define ERANGE 34
#define EIO 5
#define ENODEV 19
#define EBUSY 16
#define ENOSPC 28
#define ENOTEMPTY 39
#define ENAMETOOLONG 36
#define ENOTSUP 95
#define ETIMEDOUT 110
#define ENETUNREACH 101
#define EADDRINUSE 98
#define EMSGSIZE 90
#define EDESTADDRREQ 89
#define ENOTCONN 107
#define ECONNRESET 104
#define ECONNREFUSED 111
#define ENOSYS 38

#ifdef __cplusplus
}
#endif

#endif
