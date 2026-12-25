#include <abi.h>
#include <stat.h>
#include "poll.h"
#include "unistd.h"
#include "limits.h"
#include "errno.h"
#include "stdio.h"
#include "stdlib.h"
#include "string.h"
#include "stdarg.h"
#include "fcntl.h"
#include "sys/time.h"
#include "sys/ioctl.h"
#include "sys/resource.h"
#include "pwd.h"
#include "utime.h"

int errno;

_Static_assert(SYSCALL_TRAP_VECTOR == 0x80, "abi: trap vector");

static long syscall1(long num, long arg)
{
    long ret;

    __asm__ volatile(
        "int $0x80"
        : "=a"(ret)
        : "a"(num), "D"(arg)
        : "memory");
    return ret;
}

void sleep(unsigned long ms)
{
    syscall1(SYS_SLEEP, (long)ms);
}

int usleep(useconds_t usec)
{
    unsigned long ms = ((unsigned long)usec + 999UL) / 1000UL;
    if (ms == 0 && usec != 0)
        ms = 1;
    sleep(ms);
    return 0;
}

int sched_yield(void)
{
    long r = syscall1(SYS_YIELD, 0);

    return r < 0 ? -1 : 0;
}

static long syscall3(long num, long a, long b, long c)
{
    long ret;

    __asm__ volatile(
        "int $0x80"
        : "=a"(ret)
        : "a"(num), "D"(a), "S"(b), "d"(c)
        : "memory");
    return ret;
}

static long syscall4(long num, long a, long b, long c, long d)
{
    register long rcx asm("rcx") = d;
    long ret;

    __asm__ volatile(
        "int $0x80"
        : "=a"(ret)
        : "a"(num), "D"(a), "S"(b), "d"(c), "r"(rcx)
        : "memory");
    return ret;
}

static long syscall5(long num, long a, long b, long c, long d, long e)
{
    register long rcx asm("rcx") = d;
    register long r8 asm("r8") = e;
    long ret;

    __asm__ volatile(
        "int $0x80"
        : "=a"(ret)
        : "a"(num), "D"(a), "S"(b), "d"(c), "r"(rcx), "r"(r8)
        : "memory");
    return ret;
}

static long syscall6(long num, long a, long b, long c, long d, long e,
                     long f)
{
    register long rcx asm("rcx") = d;
    register long r8 asm("r8") = e;
    register long r9 asm("r9") = f;
    long ret;

    __asm__ volatile(
        "int $0x80"
        : "=a"(ret)
        : "a"(num), "D"(a), "S"(b), "d"(c), "r"(rcx), "r"(r8), "r"(r9)
        : "memory");
    return ret;
}

static long syscall2(long num, long a, long b)
{
    long ret;

    __asm__ volatile(
        "int $0x80"
        : "=a"(ret)
        : "a"(num), "D"(a), "S"(b)
        : "memory");
    return ret;
}

static int ret_errno(long r)
{
    int e = (int)-r;

    if (e <= 0 || e > 133)
        e = EIO;
    return e;
}

int poll(struct pollfd *fds, unsigned long nfds, int timeout_ms)
{
    long r = syscall3(SYS_POLL, (long)fds, (long)nfds, (long)timeout_ms);

    if (r < 0)
    {
        errno = ret_errno(r);
        return -1;
    }
    return (int)r;
}

ssize_t write(int fd, const void *buf, size_t len)
{
    long r = syscall3(SYS_WRITE, (long)fd, (long)buf, (long)len);

    if (r < 0)
    {
        errno = (r == -1) ? EBADF : ret_errno(r);
        return -1;
    }
    return (ssize_t)r;
}

ssize_t read(int fd, void *buf, size_t len)
{
    long r = syscall3(SYS_READ, (long)fd, (long)buf, (long)len);

    if (r < 0)
    {
        errno = (r == -1) ? EBADF : ret_errno(r);
        return -1;
    }
    return (ssize_t)r;
}

void _exit(int code)
{
    syscall1(SYS_EXIT, (long)code);
    for (;;)
    {
    }
}

#define ATEXIT_MAX 32
static void (*g_atexit[ATEXIT_MAX])(void);
static int g_atexit_count;

int atexit(void (*func)(void))
{
    if (func == NULL || g_atexit_count >= ATEXIT_MAX)
        return -1;
    g_atexit[g_atexit_count++] = func;
    return 0;
}

void exit(int code)
{
    while (g_atexit_count > 0)
    {
        void (*fn)(void) = g_atexit[--g_atexit_count];

        fn();
    }
    (void)fflush(NULL);
    _exit(code);
}

int open(const char *path, int flags, ...)
{
    mode_t mode = 0;
    long r;

    if (flags & O_CREAT)
    {
        va_list ap;

        va_start(ap, flags);
        mode = (mode_t)va_arg(ap, int);
        va_end(ap);
    }
    r = syscall3(SYS_OPEN, (long)path, (long)flags, (long)mode);
    if (r < 0)
    {
        errno = (r == -1) ? EIO : ret_errno(r);
        return -1;
    }
    return (int)r;
}

int close(int fd)
{
    long r = syscall1(SYS_CLOSE, (long)fd);

    if (r < 0)
    {
        errno = EBADF;
        return -1;
    }
    return 0;
}

int dup(int oldfd)
{
    long r = syscall1(SYS_DUP, (long)oldfd);

    if (r < 0)
    {
        errno = EBADF;
        return -1;
    }
    return (int)r;
}

int dup2(int oldfd, int newfd)
{
    long r = syscall3(SYS_DUP2, (long)oldfd, (long)newfd, 0);

    if (r < 0)
    {
        errno = EBADF;
        return -1;
    }
    return (int)r;
}

off_t lseek(int fd, off_t offset, int whence)
{
    long r = syscall3(SYS_LSEEK, (long)fd, offset, (long)whence);

    if (r < 0)
    {
        errno = (r == -1) ? EBADF : ret_errno(r);
        return -1;
    }
    return (off_t)r;
}

int execve(const char *path, char *const argv[], char *const envp[])
{
    long r = syscall3(SYS_EXECVE, (long)path, (long)argv, (long)envp);

    if (r < 0)
    {
        errno = (r == -1) ? ENOENT : ret_errno(r);
        return -1;
    }
    return 0;
}

int execv(const char *path, char *const argv[])
{
    return execve(path, argv, environ);
}

int execvp(const char *file, char *const argv[])
{
    const char *path;
    char buf[512];

    if (file == NULL || file[0] == '\0')
    {
        errno = ENOENT;
        return -1;
    }
    if (strchr(file, '/') != NULL)
        return execve(file, argv, environ);
    path = getenv("PATH");
    if (path == NULL || path[0] == '\0')
        path = "/bin:/sbin";
    while (1)
    {
        const char *end = strchr(path, ':');
        unsigned long len = end != NULL ? (unsigned long)(end - path)
                                        : strlen(path);

        if (len == 0)
        {
            if (strlen(file) + 1 <= sizeof(buf))
            {
                strcpy(buf, file);
                (void)execve(buf, argv, environ);
            }
        }
        else if (len + 1 + strlen(file) + 1 <= sizeof(buf))
        {
            unsigned long i;

            for (i = 0; i < len; i++)
                buf[i] = path[i];
            buf[len] = '/';
            strcpy(buf + len + 1, file);
            (void)execve(buf, argv, environ);
        }
        if (end == NULL)
            break;
        path = end + 1;
    }
    errno = ENOENT;
    return -1;
}

int execl(const char *path, const char *arg, ...)
{
    char *argv[64];
    int argc = 0;
    va_list ap;

    argv[argc++] = (char *)arg;
    va_start(ap, arg);
    while (argc < 64 && arg != NULL)
    {
        char *next = va_arg(ap, char *);

        argv[argc++] = next;
        arg = next;
    }
    va_end(ap);
    if (argc == 64)
        argv[63] = NULL;
    return execv(path, argv);
}

int execlp(const char *file, const char *arg, ...)
{
    char *argv[64];
    int argc = 0;
    va_list ap;

    argv[argc++] = (char *)arg;
    va_start(ap, arg);
    while (argc < 64 && arg != NULL)
    {
        char *next = va_arg(ap, char *);

        argv[argc++] = next;
        arg = next;
    }
    va_end(ap);
    if (argc == 64)
        argv[63] = NULL;
    return execvp(file, argv);
}

pid_t fork(void)
{
    return (pid_t)syscall1(SYS_FORK, 0);
}

pid_t vfork(void)
{
    return fork();
}

pid_t waitpid(pid_t pid, int *status, int options)
{
    long r = syscall3(SYS_WAIT, (long)pid, (long)status, (long)options);

    if (r < 0)
    {
        errno = ret_errno(r);
        return -1;
    }
    return (pid_t)r;
}

pid_t wait(int *status)
{
    return waitpid(-1, status, 0);
}

pid_t wait_nohang(int *status)
{
    return waitpid(-1, status, WNOHANG);
}

pid_t getpid(void)
{
    return (pid_t)syscall1(SYS_GETPID, 0);
}

pid_t getppid(void)
{
    return (pid_t)syscall1(SYS_GETPPID, 0);
}

pid_t getpgrp(void)
{
    long r = syscall1(SYS_GETPGRP, 0);

    if (r < 0)
    {
        errno = ret_errno(r);
        return -1;
    }
    return (pid_t)r;
}

pid_t getpgid(pid_t pid)
{
    long r = syscall1(SYS_GETPGID, (long)pid);

    if (r < 0)
    {
        errno = ret_errno(r);
        return -1;
    }
    return (pid_t)r;
}

int setpgid(pid_t pid, pid_t pgid)
{
    long r = syscall2(SYS_SETPGID, (long)pid, (long)pgid);

    if (r < 0)
    {
        errno = ret_errno(r);
        return -1;
    }
    return 0;
}

pid_t setsid(void)
{
    long r = syscall1(SYS_SETSID, 0);

    if (r < 0)
    {
        errno = ret_errno(r);
        return -1;
    }
    return (pid_t)r;
}

pid_t getsid(pid_t pid)
{
    long r = syscall1(SYS_GETSID, (long)pid);

    if (r < 0)
    {
        errno = ret_errno(r);
        return -1;
    }
    return (pid_t)r;
}

int setpgrp(void)
{
    return setpgid(0, 0);
}

uid_t getuid(void)
{
    return (uid_t)syscall1(SYS_GETUID, 0);
}

uid_t geteuid(void)
{
    return (uid_t)syscall1(SYS_GETEUID, 0);
}

gid_t getgid(void)
{
    return (gid_t)syscall1(SYS_GETGID, 0);
}

gid_t getegid(void)
{
    return (gid_t)syscall1(SYS_GETEGID, 0);
}

int getresuid(uid_t *ruid, uid_t *euid, uid_t *suid)
{
    long r = syscall3(SYS_GETRESUID, (long)ruid, (long)euid, (long)suid);

    if (r < 0)
    {
        errno = ret_errno(r);
        return -1;
    }
    return 0;
}

int getresgid(gid_t *rgid, gid_t *egid, gid_t *sgid)
{
    long r = syscall3(SYS_GETRESGID, (long)rgid, (long)egid, (long)sgid);

    if (r < 0)
    {
        errno = ret_errno(r);
        return -1;
    }
    return 0;
}

int setuid(uid_t uid)
{
    long r = syscall1(SYS_SETUID, (long)(uint32_t)uid);

    if (r < 0)
    {
        errno = ret_errno(r);
        return -1;
    }
    return 0;
}

int setgid(gid_t gid)
{
    long r = syscall1(SYS_SETGID, (long)(uint32_t)gid);

    if (r < 0)
    {
        errno = ret_errno(r);
        return -1;
    }
    return 0;
}

int seteuid(uid_t euid)
{
    long r = syscall1(SYS_SETEUID, (long)(uint32_t)euid);

    if (r < 0)
    {
        errno = ret_errno(r);
        return -1;
    }
    return 0;
}

int setegid(gid_t egid)
{
    long r = syscall1(SYS_SETEGID, (long)(uint32_t)egid);

    if (r < 0)
    {
        errno = ret_errno(r);
        return -1;
    }
    return 0;
}

int setreuid(uid_t ruid, uid_t euid)
{
    long r = syscall2(SYS_SETREUID, (long)(uint32_t)ruid,
                      (long)(uint32_t)euid);

    if (r < 0)
    {
        errno = ret_errno(r);
        return -1;
    }
    return 0;
}

int setregid(gid_t rgid, gid_t egid)
{
    long r = syscall2(SYS_SETREGID, (long)(uint32_t)rgid,
                      (long)(uint32_t)egid);

    if (r < 0)
    {
        errno = ret_errno(r);
        return -1;
    }
    return 0;
}

int setresuid(uid_t ruid, uid_t euid, uid_t suid)
{
    long r = syscall3(SYS_SETRESUID, (long)(uint32_t)ruid,
                      (long)(uint32_t)euid, (long)(uint32_t)suid);

    if (r < 0)
    {
        errno = ret_errno(r);
        return -1;
    }
    return 0;
}

int setresgid(gid_t rgid, gid_t egid, gid_t sgid)
{
    long r = syscall3(SYS_SETRESGID, (long)(uint32_t)rgid,
                      (long)(uint32_t)egid, (long)(uint32_t)sgid);

    if (r < 0)
    {
        errno = ret_errno(r);
        return -1;
    }
    return 0;
}

int setgroups(size_t size, const gid_t *list)
{
    long r = syscall2(SYS_SETGROUPS, (long)size, (long)list);

    if (r < 0)
    {
        errno = ret_errno(r);
        return -1;
    }
    return 0;
}

int getgroups(int size, gid_t *list)
{
    long r = syscall2(SYS_GETGROUPS, (long)size, (long)list);

    if (r < 0)
    {
        errno = ret_errno(r);
        return -1;
    }
    return (int)r;
}

int chroot(const char *path)
{
    long r = syscall1(SYS_CHROOT, (long)path);

    if (r < 0)
    {
        errno = ret_errno(r);
        return -1;
    }
    return 0;
}

int brk(void *addr)
{
    long r = syscall1(SYS_BRK, (long)addr);

    return r < 0 ? -1 : 0;
}

int pipe(int fds[2])
{
    long r = syscall3(SYS_PIPE, (long)fds, 0, 0);

    if (r < 0)
    {
        errno = (r == -1) ? ENOMEM : ret_errno(r);
        return -1;
    }
    return 0;
}

int pty_open(int fds[2])
{
    long r = syscall1(SYS_OPENPTY, (long)fds);

    if (r < 0)
    {
        errno = ret_errno(r);
        return -1;
    }
    return 0;
}

int socketpair(int domain, int type, int protocol, int sv[2])
{
    long r;

    (void)protocol;
    r = syscall3(SYS_SOCKETPAIR, (long)domain, (long)type, (long)sv);
    if (r < 0)
    {
        errno = ret_errno(r);
        return -1;
    }
    return 0;
}

int mkfifo(const char *path, mode_t mode)
{
    long r = syscall2(SYS_MKFIFO, (long)path, (long)mode);

    if (r < 0)
    {
        errno = ret_errno(r);
        return -1;
    }
    return 0;
}

/* AF_UNIX SOCK_SEQPACKET 命名 socket 最小集合。 */
int socket(int domain, int type, int protocol)
{
    long r;

    (void)protocol;
    r = syscall3(SYS_SOCKET, (long)domain, (long)type, 0);
    if (r < 0)
    {
        errno = ret_errno(r);
        return -1;
    }
    return (int)r;
}

int bind(int fd, const struct sockaddr *addr, socklen_t addrlen)
{
    long r = syscall3(SYS_BIND, (long)fd, (long)addr, (long)addrlen);

    if (r < 0)
    {
        errno = ret_errno(r);
        return -1;
    }
    return 0;
}

int listen(int fd, int backlog)
{
    long r = syscall2(SYS_LISTEN, (long)fd, (long)backlog);

    if (r < 0)
    {
        errno = ret_errno(r);
        return -1;
    }
    return 0;
}

int accept(int fd, struct sockaddr *addr, socklen_t *addrlen)
{
    long r = syscall3(SYS_ACCEPT, (long)fd, (long)addr, (long)addrlen);

    if (r < 0)
    {
        errno = ret_errno(r);
        return -1;
    }
    return (int)r;
}

int connect(int fd, const struct sockaddr *addr, socklen_t addrlen)
{
    long r = syscall3(SYS_CONNECT, (long)fd, (long)addr, (long)addrlen);

    if (r < 0)
    {
        errno = ret_errno(r);
        return -1;
    }
    return 0;
}

ssize_t sendto(int fd, const void *buf, size_t len, int flags,
               const struct sockaddr *dest_addr, socklen_t addrlen)
{
    long r = syscall6(SYS_SENDTO, (long)fd, (long)buf, (long)len,
                      (long)flags, (long)dest_addr, (long)addrlen);

    if (r < 0)
    {
        errno = ret_errno(r);
        return -1;
    }
    return (ssize_t)r;
}

ssize_t send(int fd, const void *buf, size_t len, int flags)
{
    return sendto(fd, buf, len, flags, NULL, 0);
}

ssize_t recvfrom(int fd, void *buf, size_t len, int flags,
                 struct sockaddr *src_addr, socklen_t *addrlen)
{
    long r = syscall6(SYS_RECVFROM, (long)fd, (long)buf, (long)len,
                      (long)flags, (long)src_addr, (long)addrlen);

    if (r < 0)
    {
        errno = ret_errno(r);
        return -1;
    }
    return (ssize_t)r;
}

ssize_t recv(int fd, void *buf, size_t len, int flags)
{
    return recvfrom(fd, buf, len, flags, NULL, NULL);
}

ssize_t sendmsg(int fd, const struct msghdr *msg, int flags)
{
    long r = syscall3(SYS_SENDMSG, (long)fd, (long)msg, (long)flags);

    if (r < 0)
    {
        errno = ret_errno(r);
        return -1;
    }
    return (ssize_t)r;
}

ssize_t recvmsg(int fd, struct msghdr *msg, int flags)
{
    long r = syscall3(SYS_RECVMSG, (long)fd, (long)msg, (long)flags);

    if (r < 0)
    {
        errno = ret_errno(r);
        return -1;
    }
    return (ssize_t)r;
}

int shutdown(int fd, int how)
{
    long r = syscall2(SYS_SHUTDOWN, (long)fd, (long)how);

    if (r < 0)
    {
        errno = ret_errno(r);
        return -1;
    }
    return 0;
}

int setsockopt(int fd, int level, int optname, const void *optval,
               socklen_t optlen)
{
    (void)fd;
    (void)level;
    (void)optname;
    (void)optval;
    (void)optlen;
    return 0;
}

int getsockopt(int fd, int level, int optname, void *optval,
               socklen_t *optlen)
{
    if (level == SOL_SOCKET && optname == SO_ERROR)
    {
        int err = 0;

        if (optval == NULL || optlen == NULL ||
            *optlen < (socklen_t)sizeof(int))
        {
            errno = EINVAL;
            return -1;
        }
        memcpy(optval, &err, sizeof(err));
        *optlen = (socklen_t)sizeof(err);
        return 0;
    }
    (void)fd;
    (void)level;
    (void)optname;
    (void)optval;
    (void)optlen;
    errno = ENOTSUP;
    return -1;
}

int getsockname(int fd, struct sockaddr *addr, socklen_t *addrlen)
{
    long r = syscall3(SYS_GETSOCKNAME, (long)fd, (long)addr, (long)addrlen);

    if (r < 0)
    {
        errno = ret_errno(r);
        return -1;
    }
    return 0;
}

int getpeername(int fd, struct sockaddr *addr, socklen_t *addrlen)
{
    long r = syscall3(SYS_GETPEERNAME, (long)fd, (long)addr, (long)addrlen);

    if (r < 0)
    {
        errno = ret_errno(r);
        return -1;
    }
    return 0;
}

int chdir(const char *path)
{
    long r = syscall1(SYS_CHDIR, (long)path);

    if (r < 0)
    {
        errno = ret_errno(r);
        return -1;
    }
    return 0;
}

char *getcwd(char *buf, size_t size)
{
    long r;

    if (buf == NULL || size == 0)
    {
        errno = EINVAL;
        return NULL;
    }
    r = syscall2(SYS_GETCWD, (long)buf, (long)size);
    if (r < 0)
    {
        errno = ret_errno(r);
        return NULL;
    }
    return buf;
}

int unlink(const char *path)
{
    long r = syscall1(SYS_UNLINK, (long)path);

    if (r < 0)
    {
        errno = ret_errno(r);
        return -1;
    }
    return 0;
}

int rename(const char *from, const char *to)
{
    long r = syscall2(SYS_RENAME, (long)from, (long)to);

    if (r < 0)
    {
        errno = ret_errno(r);
        return -1;
    }
    return 0;
}

mode_t umask(mode_t mask)
{
    long r = syscall1(SYS_UMASK, (long)(mask & 0777));

    if (r < 0)
        return 0;
    return (mode_t)r;
}

int mkdir(const char *path, mode_t mode)
{
    long r = syscall2(SYS_MKDIR, (long)path, (long)(mode & 07777));

    if (r < 0)
    {
        errno = ret_errno(r);
        return -1;
    }
    return 0;
}

int rmdir(const char *path)
{
    long r = syscall1(SYS_RMDIR, (long)path);

    if (r < 0)
    {
        errno = ret_errno(r);
        return -1;
    }
    return 0;
}

static void fill_stat_from_raw(const csos_stat_t *raw, struct stat *out)
{
    memset(out, 0, sizeof(*out));
    out->st_ino = (ino_t)raw->ino;
    out->st_mode = (mode_t)raw->mode;
    out->st_nlink = (nlink_t)(raw->nlink ? raw->nlink : 1);
    out->st_uid = (uid_t)raw->uid;
    out->st_gid = (gid_t)raw->gid;
    out->st_size = (off_t)raw->size;
    out->st_blksize = 4096;
    out->st_blocks = (blkcnt_t)raw->blocks;
    out->st_atim.tv_sec = (time_t)raw->atime_sec;
    out->st_atim.tv_nsec = (long)raw->atime_ns;
    out->st_mtim.tv_sec = (time_t)raw->mtime_sec;
    out->st_mtim.tv_nsec = (long)raw->mtime_ns;
    out->st_ctim.tv_sec = (time_t)raw->ctime_sec;
    out->st_ctim.tv_nsec = (long)raw->ctime_ns;
}

int stat(const char *path, struct stat *out)
{
    csos_stat_t raw;
    long r;

    if (out == NULL)
    {
        errno = EFAULT;
        return -1;
    }
    r = syscall2(SYS_STAT, (long)path, (long)&raw);
    if (r < 0)
    {
        errno = ret_errno(r);
        return -1;
    }
    fill_stat_from_raw(&raw, out);
    return 0;
}

int lstat(const char *path, struct stat *out)
{
    return stat(path, out);
}

int fstat(int fd, struct stat *out)
{
    off_t cur;
    off_t end;
    long r;
    csos_stat_t raw;

    if (out == NULL || fd < 0)
    {
        errno = EBADF;
        return -1;
    }
    r = syscall2(SYS_FSTAT, (long)fd, (long)&raw);
    if (r == 0)
    {
        fill_stat_from_raw(&raw, out);
        return 0;
    }
    if (ret_errno(r) != ENOTSUP)
    {
        errno = ret_errno(r);
        return -1;
    }
    memset(out, 0, sizeof(*out));
    cur = lseek(fd, 0, SEEK_CUR);
    if (cur < 0)
    {
        cur = 0;
    }
    errno = 0;
    end = lseek(fd, 0, SEEK_END);
    if (end < 0)
    {
        /* 非可寻址 fd（console/kbd/pipe/socket）按字符设备返回 */
        out->st_mode = S_IFCHR | 0600;
        out->st_nlink = 1;
        return 0;
    }
    r = lseek(fd, cur, SEEK_SET);
    (void)r;
    out->st_mode = S_IFREG | 0644;
    out->st_size = end;
    out->st_nlink = 1;
    out->st_blksize = 4096;
    out->st_blocks = (blkcnt_t)((end + 511) / 512);
    return 0;
}

int chmod(const char *path, mode_t mode)
{
    long r = syscall2(SYS_CHMOD, (long)path, (long)mode);

    if (r < 0)
    {
        errno = ret_errno(r);
        return -1;
    }
    return 0;
}

int fchmod(int fd, mode_t mode)
{
    long r = syscall2(SYS_FCHMOD, (long)fd, (long)mode);

    if (r < 0)
    {
        errno = ret_errno(r);
        return -1;
    }
    return 0;
}

int utimensat(int dirfd, const char *pathname,
              const struct timespec times[2], int flags)
{
    long r = syscall4(SYS_UTIMENSAT, (long)dirfd, (long)pathname,
                      (long)times, (long)flags);

    if (r < 0)
    {
        errno = ret_errno(r);
        return -1;
    }
    return 0;
}

int futimens(int fd, const struct timespec times[2])
{
    long r = syscall2(SYS_FUTIMENS, (long)fd, (long)times);

    if (r < 0)
    {
        errno = ret_errno(r);
        return -1;
    }
    return 0;
}

int access(const char *path, int mode)
{
    long r = syscall2(SYS_ACCESS, (long)path, (long)mode);

    if (r < 0)
    {
        errno = ret_errno(r);
        return -1;
    }
    return 0;
}

int isatty(int fd)
{
    long r = syscall1(SYS_ISATTY, (long)fd);

    if (r < 0)
    {
        errno = ret_errno(r);
        return 0;
    }
    if (r == 0)
    {
        errno = ENOTTY;
        return 0;
    }
    return 1;
}

char *mktemp(char *tmpl)
{
    static unsigned long seq;
    static const char chars[] =
        "abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789";
    unsigned long len;
    unsigned long v;
    int i;

    if (tmpl == NULL)
    {
        errno = EINVAL;
        return NULL;
    }
    len = strlen(tmpl);
    if (len < 6 || strcmp(tmpl + len - 6, "XXXXXX") != 0)
    {
        if (len > 0)
            tmpl[0] = '\0';
        errno = EINVAL;
        return NULL;
    }
    v = (unsigned long)getpid() * 1103515245UL + (seq++);
    if (v == 0)
        v = 0x9e3779b9UL;
    for (i = 0; i < 6; i++)
    {
        tmpl[len - 6 + (unsigned long)i] =
            chars[(v >> (i * 5)) % (sizeof(chars) - 1)];
        v = v * 1103515245UL + 12345UL;
    }
    return tmpl;
}

long pathconf(const char *path, int name)
{
    if (path == NULL || path[0] == '\0')
    {
        errno = EINVAL;
        return -1;
    }
    switch (name)
    {
    case _PC_LINK_MAX:
        return 1;
    case _PC_NAME_MAX:
        return NAME_MAX;
    case _PC_PATH_MAX:
        return PATH_MAX;
    case _PC_PIPE_BUF:
        return 4096;
    case _PC_CHOWN_RESTRICTED:
        return 1;
    case _PC_NO_TRUNC:
        return 1;
    default:
        errno = EINVAL;
        return -1;
    }
}

long fpathconf(int fd, int name)
{
    if (fd < 0)
    {
        errno = EBADF;
        return -1;
    }
    return pathconf("/", name);
}

long readlink(const char *path, char *buf, size_t bufsiz)
{
    long r;

    if (bufsiz == 0)
    {
        errno = EINVAL;
        return -1;
    }
    r = syscall3(SYS_READLINK, (long)path, (long)buf, (long)bufsiz);
    if (r < 0)
    {
        errno = ret_errno(r);
        return -1;
    }
    return r;
}

int truncate(const char *path, off_t length)
{
    long r;

    if (length < 0)
    {
        errno = EINVAL;
        return -1;
    }
    r = syscall2(SYS_TRUNCATE, (long)path, (long)length);
    if (r < 0)
    {
        errno = ret_errno(r);
        return -1;
    }
    return 0;
}

int ftruncate(int fd, off_t length)
{
    long r;

    if (length < 0)
    {
        errno = EINVAL;
        return -1;
    }
    r = syscall2(SYS_FTRUNCATE, (long)fd, (long)length);
    if (r < 0)
    {
        errno = ret_errno(r);
        return -1;
    }
    return 0;
}

int link(const char *oldpath, const char *newpath)
{
    (void)oldpath;
    (void)newpath;
    errno = ENOTSUP;
    return -1;
}

int symlink(const char *target, const char *linkpath)
{
    long r = syscall2(SYS_SYMLINK, (long)target, (long)linkpath);

    if (r < 0)
    {
        errno = ret_errno(r);
        return -1;
    }
    return 0;
}

int fsync(int fd)
{
    long r = syscall1(SYS_FSYNC, (long)fd);

    if (r < 0)
    {
        errno = ret_errno(r);
        return -1;
    }
    return 0;
}

void sync(void)
{
    (void)syscall1(SYS_SYNC, 0);
}

int chown(const char *path, uid_t owner, gid_t group)
{
    long r = syscall3(SYS_CHOWN, (long)path, (long)(uint32_t)owner,
                      (long)(uint32_t)group);

    if (r < 0)
    {
        errno = ret_errno(r);
        return -1;
    }
    return 0;
}

int fchown(int fd, uid_t owner, gid_t group)
{
    long r = syscall3(SYS_FCHOWN, (long)fd, (long)(uint32_t)owner,
                      (long)(uint32_t)group);

    if (r < 0)
    {
        errno = ret_errno(r);
        return -1;
    }
    return 0;
}

int gethostname(char *name, size_t len)
{
    static const char host[] = "csos";

    if (name == NULL || len == 0)
    {
        errno = EINVAL;
        return -1;
    }
    if (len <= sizeof(host) - 1)
    {
        memcpy(name, host, len - 1);
        name[len - 1] = '\0';
    }
    else
    {
        memcpy(name, host, sizeof(host));
    }
    return 0;
}

int utimes(const char *path, const struct timeval times[2])
{
    struct timespec ts[2];

    if (times != NULL)
    {
        ts[0].tv_sec = times[0].tv_sec;
        ts[0].tv_nsec = times[0].tv_usec * 1000;
        ts[1].tv_sec = times[1].tv_sec;
        ts[1].tv_nsec = times[1].tv_usec * 1000;
        return utimensat(AT_FDCWD, path, ts, 0);
    }
    return utimensat(AT_FDCWD, path, NULL, 0);
}

int utime(const char *path, const struct utimbuf *times)
{
    struct timespec ts[2];

    if (times != NULL)
    {
        ts[0].tv_sec = times->actime;
        ts[0].tv_nsec = 0;
        ts[1].tv_sec = times->modtime;
        ts[1].tv_nsec = 0;
        return utimensat(AT_FDCWD, path, ts, 0);
    }
    return utimensat(AT_FDCWD, path, NULL, 0);
}

int ioctl(int fd, unsigned long request, ...)
{
    va_list ap;
    unsigned long arg = 0;
    long r;

    va_start(ap, request);
    arg = va_arg(ap, unsigned long);
    va_end(ap);
    r = syscall3(SYS_IOCTL, (long)fd, (long)request, (long)arg);
    if (r < 0)
    {
        errno = ret_errno(r);
        return -1;
    }
    return (int)r;
}

int getrusage(int who, struct rusage *usage)
{
    (void)who;
    if (usage != NULL)
        memset(usage, 0, sizeof(*usage));
    return 0;
}

int getrlimit(int resource, struct rlimit *rlim)
{
    if (resource != RLIMIT_NOFILE || rlim == NULL)
    {
        errno = EINVAL;
        return -1;
    }
    rlim->rlim_cur = 256;
    rlim->rlim_max = 256;
    return 0;
}

int setrlimit(int resource, const struct rlimit *rlim)
{
    (void)resource;
    (void)rlim;
    errno = ENOTSUP;
    return -1;
}

long getpagesize(void)
{
    return 4096;
}

long sysconf(int name)
{
    switch (name)
    {
    case _SC_PAGESIZE:
        return 4096;
    case _SC_CLK_TCK:
        return 100;
    case _SC_OPEN_MAX:
        return 256;
    case _SC_NGROUPS_MAX:
        return NGROUPS_MAX;
    case _SC_ARG_MAX:
        return ARG_MAX;
    case _SC_CHILD_MAX:
        return 256;
    case _SC_STREAM_MAX:
        return 256;
    case _SC_TZNAME_MAX:
        return 6;
    case _SC_JOB_CONTROL:
    case _SC_SAVED_IDS:
        return 1;
    case _SC_VERSION:
        return 200809L;
    case _SC_NPROCESSORS_CONF:
    case _SC_NPROCESSORS_ONLN:
        return 1;
    case _SC_PHYS_PAGES:
    case _SC_AVPHYS_PAGES:
        return 131072; /* 512 MiB at 4 KiB pages */
    default:
        errno = EINVAL;
        return -1;
    }
}

int fdatasync(int fd)
{
    return fsync(fd);
}

void tzset(void)
{
}

int getitimer(int which, struct itimerval *curr_value)
{
    (void)which;
    if (curr_value != NULL)
        memset(curr_value, 0, sizeof(*curr_value));
    return 0;
}

int setitimer(int which, const struct itimerval *new_value,
              struct itimerval *old_value)
{
    (void)which;
    (void)new_value;
    if (old_value != NULL)
        memset(old_value, 0, sizeof(*old_value));
    return 0;
}

char *mkdtemp(char *tmpl)
{
    static const char chars[] =
        "abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789";
    static unsigned long seq;
    unsigned long len;
    unsigned long v;
    int tries;
    int i;

    if (tmpl == NULL)
    {
        errno = EINVAL;
        return NULL;
    }
    len = strlen(tmpl);
    if (len < 6 || strcmp(tmpl + len - 6, "XXXXXX") != 0)
    {
        errno = EINVAL;
        return NULL;
    }
    v = (unsigned long)getpid() * 1103515245UL + (seq++);
    for (tries = 0; tries < 100; tries++)
    {
        unsigned long x = v + (unsigned long)tries * 2654435761UL;
        for (i = 0; i < 6; i++)
        {
            tmpl[len - 6 + (unsigned long)i] =
                chars[(x >> (i * 5)) % (sizeof(chars) - 1)];
            x = x * 1103515245UL + 12345UL;
        }
        if (mkdir(tmpl, 0700) == 0)
            return tmpl;
        if (errno != EEXIST)
            return NULL;
    }
    errno = EEXIST;
    return NULL;
}

char *ttyname(int fd)
{
    if (fd < 0)
    {
        errno = EBADF;
        return NULL;
    }
    return "/dev/tty";
}

int mkstemp(char *tmpl)
{
    if (tmpl == NULL || mktemp(tmpl) == NULL)
        return -1;
    return open(tmpl, O_RDWR | O_CREAT | O_EXCL, 0600);
}

FILE *popen(const char *command, const char *type)
{
    (void)command;
    (void)type;
    errno = ENOSYS;
    return NULL;
}

int pclose(FILE *stream)
{
    (void)stream;
    errno = ENOSYS;
    return -1;
}

int fcntl(int fd, int cmd, ...)
{
    va_list ap;
    unsigned long arg;

    va_start(ap, cmd);
    arg = va_arg(ap, unsigned long);
    va_end(ap);

    if (cmd == F_GETFL || cmd == F_SETFL)
    {
        long r = syscall3(SYS_FCNTL, (long)fd, (long)cmd, (long)arg);

        if (r < 0)
        {
            errno = ret_errno(r);
            return -1;
        }
        return (int)r;
    }
    switch (cmd)
    {
    case F_DUPFD:
    case F_DUPFD_CLOEXEC:
        return dup(fd);
    case F_GETFD:
    case F_SETFD:
        return 0;
    case F_GETLK:
    {
        /* 单写者桩：始终报告没有其他进程持锁 */
        struct flock *lk = (struct flock *)arg;

        if (lk != NULL)
        {
            lk->l_type = F_UNLCK;
            lk->l_pid = 0;
        }
        return 0;
    }
    case F_SETLK:
    case F_SETLKW:
        /* 内核无记录锁；单进程下锁请求直接视为成功 */
        return 0;
    default:
        errno = EINVAL;
        return -1;
    }
}

int mprotect(void *addr, size_t len, int prot)
{
    (void)addr;
    (void)len;
    (void)prot;
    return 0;
}

int madvise(void *addr, size_t len, int advice)
{
    (void)addr;
    (void)len;
    (void)advice;
    return 0;
}

long getdents(const char *path, void *buf, unsigned long cap)
{
    long r = syscall3(SYS_GETDENTS, (long)path, (long)buf, (long)cap);

    if (r < 0)
    {
        errno = ret_errno(r);
        return -1;
    }
    return r;
}

long listparts(void *buf, unsigned long cap)
{
    long r = syscall2(SYS_PARTS, (long)buf, (long)cap);

    if (r < 0)
    {
        errno = ret_errno(r);
        return -1;
    }
    return r;
}

long arp_resolve(unsigned long ip_be, unsigned char mac_out[6])
{
    long r = syscall3(SYS_ARP_LOOKUP, (long)ip_be, (long)mac_out, 0);

    if (r < 0)
    {
        errno = ret_errno(r);
        return -1;
    }
    return 0;
}

long arp_table(void *buf, unsigned long cap)
{
    long r = syscall3(SYS_ARP_TABLE, (long)buf, (long)cap, 0);

    if (r < 0)
    {
        errno = ret_errno(r);
        return -1;
    }
    return r;
}

long ping(unsigned long ip_be, csos_pingres_t *out, unsigned long timeout_ms)
{
    long r = syscall3(SYS_ICMP_PING, (long)ip_be, (long)out,
                      (long)timeout_ms);

    if (r < 0)
    {
        errno = ret_errno(r);
        return -1;
    }
    return 0;
}

long netcfg_get(csos_netcfg_t *out)
{
    long r = syscall1(SYS_NETCFG_GET, (long)out);

    if (r < 0)
    {
        errno = ret_errno(r);
        return -1;
    }
    return 0;
}

long netcfg_set(const csos_netcfg_t *in)
{
    long r = syscall1(SYS_NETCFG_SET, (long)in);

    if (r < 0)
    {
        errno = ret_errno(r);
        return -1;
    }
    return 0;
}

long netdev_info(void *buf, unsigned long cap)
{
    long r = syscall2(SYS_NETDEV_INFO, (long)buf, (long)cap);

    if (r < 0)
    {
        errno = ret_errno(r);
        return -1;
    }
    return r;
}

long dhcp_info(csos_dhcp_info_t *out)
{
    long r = syscall1(SYS_DHCP_INFO, (long)out);

    if (r < 0)
    {
        errno = ret_errno(r);
        return -1;
    }
    return 0;
}

long netstat_tcp(void *buf, unsigned long cap)
{
    long r = syscall2(SYS_NETSTAT_TCP, (long)buf, (long)cap);

    if (r < 0)
    {
        errno = ret_errno(r);
        return -1;
    }
    return r;
}

long netstat_udp(void *buf, unsigned long cap)
{
    long r = syscall2(SYS_NETSTAT_UDP, (long)buf, (long)cap);

    if (r < 0)
    {
        errno = ret_errno(r);
        return -1;
    }
    return r;
}

long modeset(unsigned long w, unsigned long h)
{
    long r = syscall2(SYS_MODESET, (long)w, (long)h);

    if (r < 0)
    {
        errno = ret_errno(r);
        return -1;
    }
    return 0;
}

long wall_time(void)
{
    long r = syscall1(SYS_WALLTIME, 0);

    return r < 0 ? 0 : r;
}

long hw_caps(void)
{
    long r = syscall1(SYS_HWINFO, 0);

    return r < 0 ? 0 : r;
}

void power_off(void)
{
    (void)syscall1(SYS_POWER, 0);
}

void reboot_system(void)
{
    (void)syscall1(SYS_POWER, 1);
}

void *fbmap(void)
{
    long r = syscall1(SYS_FBMAP, 0);

    return r < 0 ? (void *)-1 : (void *)r;
}

long fbctl(int op)
{
    return syscall1(SYS_FBCTL, (long)op) < 0 ? -1 : 0;
}

long fbflush(unsigned int x, unsigned int y, unsigned int w, unsigned int h)
{
    return syscall5(SYS_FBCTL, FB_FLUSH_RECT, (long)x, (long)y, (long)w,
                    (long)h) < 0
               ? -1
               : 0;
}

void *mmap(void *addr, size_t length, int prot, int flags, int fd,
           off_t offset)
{
    long r = syscall6(SYS_MMAP, (long)addr, (long)length, (long)prot,
                      (long)flags, (long)fd, (long)offset);

    if (r < 0)
    {
        errno = ret_errno(r);
        return MAP_FAILED;
    }
    return (void *)r;
}

int munmap(void *addr, size_t length)
{
    long r = syscall2(SYS_MUNMAP, (long)addr, (long)length);

    if (r < 0)
    {
        errno = ret_errno(r);
        return -1;
    }
    return 0;
}

void *sbrk(int incr)
{
    long cur = syscall1(SYS_BRK, 0);
    long req;

    if (cur < 0)
        return (void *)-1;
    if (incr == 0)
        return (void *)cur;
    req = cur + incr;
    if (req <= 0 || (incr > 0 && req < cur) || (incr < 0 && req > cur))
        return (void *)-1;
    if (syscall1(SYS_BRK, req) < 0)
        return (void *)-1;
    return (void *)cur;
}
