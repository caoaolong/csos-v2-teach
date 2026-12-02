#include <abi.h>
#include "unistd.h"
#include "errno.h"

int errno; /* wait 失败时按内核回传填值 */

/* 用户态系统调用：int 0x80（DPL3 中断门，内核经 TSS rsp0 原子切栈）。
 * 中断门保留全部 GPR，只有 rax 被内核写入返回值。 */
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

/* 睡眠 ms 毫秒 */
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

/* 写串口与帧缓冲：返回写入字节数，失败返回 -1 */
/* 非阻塞 fd 无空间时 errno=EAGAIN */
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

/* 读 fd：阻塞返回实际字节数，失败返回 -1 */
/* O_NONBLOCK fd 无数据时 errno=EAGAIN */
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

/* 结束当前任务，不返回 */
void exit(int code)
{
    syscall1(SYS_EXIT, (long)code);
    for (;;)
    {
    }
}

/* 打开路径（flags 取 O_*）：成功返回 fd，失败返回 -1 */
long open(const char *path, int flags)
{
    return syscall3(SYS_OPEN, (long)path, (long)flags, 0);
}

/* 关闭 fd：成功返回 0，失败返回 -1（EBADF） */
long close(int fd)
{
    return syscall1(SYS_CLOSE, (long)fd);
}

/* oldfd 共享到 newfd：成功返回 newfd，失败返回 -1 */
long dup2(int oldfd, int newfd)
{
    return syscall3(SYS_DUP2, (long)oldfd, (long)newfd, 0);
}

/* 定位：成功返回新位置，失败返回 -1 */
long lseek(int fd, long offset, int whence)
{
    return syscall3(SYS_LSEEK, (long)fd, offset, (long)whence);
}

/* 装载替换为 path 指定的程序：成功不返回，失败返回 -1 */
long execve(const char *path, char *const argv[], char *const envp[])
{
    return syscall3(SYS_EXECVE, (long)path, (long)argv, (long)envp);
}

/* 复制当前任务：父返回子 pid，子返回 0，失败返回 -1 */
long fork(void)
{
    return syscall1(SYS_FORK, 0);
}

/* 阻塞回收已退出子进程：status 回填 exit 码，可传 0 */
/* 成功返回子 pid，无子返回 -1（errno=ECHILD） */
long wait(int *status)
{
    long r = syscall3(SYS_WAIT, (long)status, 0, 0);

    if (r < 0)
    {
        errno = (int)-r; /* 内核已按 -errno 回传 */
        return -1;
    }
    return r;
}

/* 取当前任务 pid；失败返回 -1 */
long getpid(void)
{
    return syscall1(SYS_GETPID, 0);
}

/* 取父任务 pid；无父返回 -1 */
long getppid(void)
{
    return syscall1(SYS_GETPPID, 0);
}

/* 堆顶设为 addr：成功返回 0，失败返回 -1 */
long brk(void *addr)
{
    long r = syscall1(SYS_BRK, (long)addr);

    return r < 0 ? -1 : 0;
}

/* 匿名管道：fds[0]=读端，fds[1]=写端；成功 0，失败 -1 */
long pipe(int fds[2])
{
    return syscall3(SYS_PIPE, (long)fds, 0, 0);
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

/* 命名管道：在 /pipe 下建节点；成功 0，失败 -1 并填 errno */
long mkfifo(const char *path, int mode)
{
    long r = syscall2(SYS_MKFIFO, (long)path, (long)mode);

    if (r < 0)
    {
        errno = (int)-r; /* 内核已按 -errno 回传 */
        return -1;
    }
    return 0;
}

/* 切换工作目录：成功 0，失败 -1 并填 errno（ENOENT/ENOTDIR） */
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

/* 取当前目录：成功 0，失败 -1 并填 errno（ERANGE=缓冲太小） */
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

/* 列目录：buf 为调用方提供的 csos_dirent_t[cap]，返回条数，失败 -1 并填 errno */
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

/* 列分区：buf 为调用方提供的 csos_part_t[cap]，返回分区数，失败 -1 并填 errno */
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

/* 运行时切换分辨率：成功 0，失败 -1 并填 errno */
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

/* 整块显存映射进本任务：返回像素起点虚地址，失败返回 (void *)-1 */
void *fbmap(void)
{
    long r = syscall1(SYS_FBMAP, 0);

    return r < 0 ? (void *)-1 : (void *)r;
}

/* 屏幕归属仲裁：成功 0，失败 -1 */
long fbctl(int op)
{
    return syscall1(SYS_FBCTL, (long)op) < 0 ? -1 : 0;
}

/* 堆顶增 incr 字节并返回旧堆顶（incr=0 查询），失败返回 (void *)-1 */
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
        return (void *)-1; /* 地址回绕或越过零页 */
    if (syscall1(SYS_BRK, req) < 0)
        return (void *)-1;
    return (void *)cur;
}
