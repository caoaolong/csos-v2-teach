#include <abi.h>
#include "unistd.h"
#include "errno.h"
#include "stdio.h"
#include "stdlib.h"
#include "string.h"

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

long write(int fd, const void *buf, unsigned long len)
{
    long r = syscall3(SYS_WRITE, (long)fd, (long)buf, (long)len);

    if (r == -EAGAIN)
    {
        errno = EAGAIN;
        return -1;
    }
    return r;
}

long read(int fd, void *buf, unsigned long len)
{
    long r = syscall3(SYS_READ, (long)fd, (long)buf, (long)len);

    if (r == -EAGAIN)
    {
        errno = EAGAIN;
        return -1;
    }
    return r;
}

void exit(int code)
{
    (void)fflush(NULL);
    syscall1(SYS_EXIT, (long)code);
    for (;;)
    {
    }
}

long open(const char *path, int flags)
{
    return syscall3(SYS_OPEN, (long)path, (long)flags, 0);
}

long close(int fd)
{
    return syscall1(SYS_CLOSE, (long)fd);
}

long dup2(int oldfd, int newfd)
{
    return syscall3(SYS_DUP2, (long)oldfd, (long)newfd, 0);
}

long lseek(int fd, long offset, int whence)
{
    return syscall3(SYS_LSEEK, (long)fd, offset, (long)whence);
}

long execve(const char *path, char *const argv[], char *const envp[])
{
    long r = syscall3(SYS_EXECVE, (long)path, (long)argv, (long)envp);

    if (r < 0)
    {
        errno = ENOENT;
        return -1;
    }
    return r;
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
        return (int)execve(file, argv, environ);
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

long fork(void)
{
    return syscall1(SYS_FORK, 0);
}

pid_t vfork(void)
{
    return (pid_t)fork();
}

pid_t waitpid(pid_t pid, int *status, int options)
{
    long r = syscall3(SYS_WAIT, (long)pid, (long)status, (long)options);

    if (r < 0)
    {
        errno = (int)-r;
        return -1;
    }
    return (pid_t)r;
}

long wait(int *status)
{
    return (long)waitpid(-1, status, 0);
}

/* 无阻塞收割 */
long wait_nohang(int *status)
{
    return (long)waitpid(-1, status, WNOHANG);
}

long getpid()
{
    return syscall1(SYS_GETPID, 0);
}

long getppid()
{
    return syscall1(SYS_GETPPID, 0);
}

long brk(void *addr)
{
    long r = syscall1(SYS_BRK, (long)addr);

    return r < 0 ? -1 : 0;
}

long pipe(int fds[2])
{
    return syscall3(SYS_PIPE, (long)fds, 0, 0);
}

long socketpair(int domain, int type, int protocol, int sv[2])
{
    long r;

    (void)protocol;
    r = syscall3(SYS_SOCKETPAIR, (long)domain, (long)type, (long)sv);
    if (r < 0)
    {
        errno = (int)-r;
        return -1;
    }
    return 0;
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

long mkfifo(const char *path, int mode)
{
    long r = syscall2(SYS_MKFIFO, (long)path, (long)mode);

    if (r < 0)
    {
        errno = (int)-r;
        return -1;
    }
    return 0;
}

/* AF_UNIX SOCK_SEQPACKET 命名 socket 的最小集合。 */
int socket(int domain, int type, int protocol)
{
    long r;

    (void)protocol;
    r = syscall3(SYS_SOCKET, (long)domain, (long)type, 0);
    if (r < 0)
    {
        errno = (int)-r;
        return -1;
    }
    return (int)r;
}

int bind(int fd, const struct sockaddr *addr, socklen_t addrlen)
{
    long r = syscall3(SYS_BIND, (long)fd, (long)addr, (long)addrlen);

    if (r < 0)
    {
        errno = (int)-r;
        return -1;
    }
    return 0;
}

int listen(int fd, int backlog)
{
    long r = syscall2(SYS_LISTEN, (long)fd, (long)backlog);

    if (r < 0)
    {
        errno = (int)-r;
        return -1;
    }
    return 0;
}

int accept(int fd)
{
    long r = syscall1(SYS_ACCEPT, (long)fd);

    if (r < 0)
    {
        errno = (int)-r;
        return -1;
    }
    return (int)r;
}

int connect(int fd, const struct sockaddr *addr, socklen_t addrlen)
{
    long r = syscall3(SYS_CONNECT, (long)fd, (long)addr, (long)addrlen);

    if (r < 0)
    {
        errno = (int)-r;
        return -1;
    }
    return 0;
}

ssize_t send(int fd, const void *buf, size_t len, int flags)
{
    return sendto(fd, buf, len, flags, NULL, 0);
}

ssize_t sendto(int fd, const void *buf, size_t len, int flags,
               const struct sockaddr *dest_addr, socklen_t addrlen)
{
    long r = syscall6(SYS_SENDTO, (long)fd, (long)buf, (long)len,
                      (long)flags, (long)dest_addr, (long)addrlen);

    if (r < 0)
    {
        errno = (int)-r;
        return -1;
    }
    return (ssize_t)r;
}

ssize_t recv(int fd, void *buf, size_t len, int flags)
{
    return recvfrom(fd, buf, len, flags, NULL, NULL);
}

ssize_t recvfrom(int fd, void *buf, size_t len, int flags,
                 struct sockaddr *src_addr, socklen_t *addrlen)
{
    long r = syscall6(SYS_RECVFROM, (long)fd, (long)buf, (long)len,
                      (long)flags, (long)src_addr, (long)addrlen);

    if (r < 0)
    {
        errno = (int)-r;
        return -1;
    }
    return (ssize_t)r;
}

long chdir(const char *path)
{
    long r = syscall1(SYS_CHDIR, (long)path);

    if (r < 0)
    {
        errno = (int)-r;
        return -1;
    }
    return 0;
}

long getcwd(char *buf, unsigned long size)
{
    long r = syscall2(SYS_GETCWD, (long)buf, (long)size);

    if (r < 0)
    {
        errno = (int)-r;
        return -1;
    }
    return 0;
}

long unlink(const char *path)
{
    long r = syscall1(SYS_UNLINK, (long)path);

    if (r < 0)
    {
        errno = (int)-r;
        return -1;
    }
    return 0;
}

long rename(const char *from, const char *to)
{
    long r = syscall2(SYS_RENAME, (long)from, (long)to);

    if (r < 0)
    {
        errno = (int)-r;
        return -1;
    }
    return 0;
}

long mkdir(const char *path, int mode)
{
    long r = syscall1(SYS_MKDIR, (long)path);

    (void)mode;
    if (r < 0)
    {
        errno = (int)-r;
        return -1;
    }
    return 0;
}

long rmdir(const char *path)
{
    long r = syscall1(SYS_RMDIR, (long)path);

    if (r < 0)
    {
        errno = (int)-r;
        return -1;
    }
    return 0;
}

long stat(const char *path, csos_stat_t *out)
{
    long r = syscall2(SYS_STAT, (long)path, (long)out);

    if (r < 0)
    {
        errno = (int)-r;
        return -1;
    }
    return 0;
}

long getdents(const char *path, void *buf, unsigned long cap)
{
    long r = syscall3(SYS_GETDENTS, (long)path, (long)buf, (long)cap);

    if (r < 0)
    {
        errno = (int)-r;
        return -1;
    }
    return r;
}

long listparts(void *buf, unsigned long cap)
{
    long r = syscall2(SYS_PARTS, (long)buf, (long)cap);

    if (r < 0)
    {
        errno = (int)-r;
        return -1;
    }
    return r;
}

long arp_resolve(unsigned long ip_be, unsigned char mac_out[6])
{
    long r = syscall3(SYS_ARP_LOOKUP, (long)ip_be, (long)mac_out, 0);

    if (r < 0)
    {
        errno = (int)-r;
        return -1;
    }
    return 0;
}

long arp_table(void *buf, unsigned long cap)
{
    long r = syscall3(SYS_ARP_TABLE, (long)buf, (long)cap, 0);

    if (r < 0)
    {
        errno = (int)-r;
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
        errno = (int)-r;
        return -1;
    }
    return 0;
}

long netcfg_get(csos_netcfg_t *out)
{
    long r = syscall1(SYS_NETCFG_GET, (long)out);

    if (r < 0)
    {
        errno = (int)-r;
        return -1;
    }
    return 0;
}

long netcfg_set(const csos_netcfg_t *in)
{
    long r = syscall1(SYS_NETCFG_SET, (long)in);

    if (r < 0)
    {
        errno = (int)-r;
        return -1;
    }
    return 0;
}

long modeset(unsigned long w, unsigned long h)
{
    long r = syscall2(SYS_MODESET, (long)w, (long)h);

    if (r < 0)
    {
        errno = (int)-r;
        return -1;
    }
    return 0;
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

void *mmap(void *addr, size_t length, int prot, int flags, int fd,
           off_t offset)
{
    long r = syscall6(SYS_MMAP, (long)addr, (long)length, (long)prot,
                      (long)flags, (long)fd, (long)offset);

    if (r < 0)
    {
        errno = (int)-r;
        return MAP_FAILED;
    }
    return (void *)r;
}

int munmap(void *addr, size_t length)
{
    long r = syscall2(SYS_MUNMAP, (long)addr, (long)length);

    if (r < 0)
    {
        errno = (int)-r;
        return -1;
    }
    return 0;
}

void *sbrk(long incr)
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
