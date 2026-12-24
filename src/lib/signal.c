#include "signal.h"
#include "unistd.h"
#include "errno.h"
#include "string.h"
#include <abi.h>

extern void __csos_sigreturn_restorer(void);

static long sig_syscall1(long num, long a)
{
    long ret;

    __asm__ volatile(
        "int $0x80"
        : "=a"(ret)
        : "a"(num), "D"(a)
        : "memory");
    return ret;
}

static long sig_syscall2(long num, long a, long b)
{
    long ret;

    __asm__ volatile(
        "int $0x80"
        : "=a"(ret)
        : "a"(num), "D"(a), "S"(b)
        : "memory");
    return ret;
}

static long sig_syscall3(long num, long a, long b, long c)
{
    long ret;

    __asm__ volatile(
        "int $0x80"
        : "=a"(ret)
        : "a"(num), "D"(a), "S"(b), "d"(c)
        : "memory");
    return ret;
}

static int sig_ret_errno(long r)
{
    int e = (int)-r;

    if (e <= 0 || e > 133)
        e = EIO;
    return e;
}

__sighandler_t signal(int signum, __sighandler_t handler)
{
    struct sigaction act;
    struct sigaction old;

    if (signum <= 0 || signum >= CSOS_SIGNAL_NSIG || handler == SIG_ERR)
    {
        errno = EINVAL;
        return SIG_ERR;
    }
    memset(&act, 0, sizeof(act));
    act.sa_handler = handler;
    sigemptyset(&act.sa_mask);
    act.sa_flags = SA_RESTART;
    act.sa_restorer = __csos_sigreturn_restorer;
    if (sigaction(signum, &act, &old) < 0)
        return SIG_ERR;
    return old.sa_handler;
}

int raise(int sig)
{
    return kill(getpid(), sig);
}

int kill(int pid, int sig)
{
    long r = sig_syscall2(SYS_KILL, (long)pid, (long)sig);

    if (r < 0)
    {
        errno = sig_ret_errno(r);
        return -1;
    }
    return 0;
}

int sigaction(int signum, const struct sigaction *act,
              struct sigaction *oldact)
{
    struct sigaction local;
    const struct sigaction *use = act;
    long r;

    if (signum <= 0 || signum >= CSOS_SIGNAL_NSIG)
    {
        errno = EINVAL;
        return -1;
    }
    if (act != NULL)
    {
        local = *act;
        if (local.sa_restorer == NULL)
            local.sa_restorer = __csos_sigreturn_restorer;
        use = &local;
    }
    r = sig_syscall3(SYS_SIGACTION, (long)signum, (long)use,
                     (long)oldact);
    if (r < 0)
    {
        errno = sig_ret_errno(r);
        return -1;
    }
    return 0;
}

int sigemptyset(sigset_t *set)
{
    if (set == NULL)
        return -1;
    set->__val[0] = 0;
    set->__val[1] = 0;
    return 0;
}

int sigfillset(sigset_t *set)
{
    if (set == NULL)
        return -1;
    set->__val[0] = ~0UL;
    set->__val[1] = ~0UL;
    return 0;
}

int sigaddset(sigset_t *set, int signum)
{
    if (set == NULL || signum < 1 || signum > 64)
        return -1;
    signum--;
    set->__val[signum / 64] |= 1UL << (signum % 64);
    return 0;
}

int sigdelset(sigset_t *set, int signum)
{
    if (set == NULL || signum < 1 || signum > 64)
        return -1;
    signum--;
    set->__val[signum / 64] &= ~(1UL << (signum % 64));
    return 0;
}

int sigprocmask(int how, const sigset_t *set, sigset_t *oldset)
{
    long r = sig_syscall3(SYS_SIGPROCMASK, (long)how, (long)set,
                          (long)oldset);

    if (r < 0)
    {
        errno = sig_ret_errno(r);
        return -1;
    }
    return 0;
}

int sigpending(sigset_t *set)
{
    long r;

    if (set == NULL)
    {
        errno = EINVAL;
        return -1;
    }
    r = sig_syscall1(SYS_SIGPENDING, (long)set);
    if (r < 0)
    {
        errno = sig_ret_errno(r);
        return -1;
    }
    return 0;
}

int sigismember(const sigset_t *set, int signum)
{
    if (set == NULL || signum < 1 || signum > 64)
    {
        errno = EINVAL;
        return -1;
    }
    signum--;
    return (set->__val[signum / 64] &
            (1UL << (signum % 64))) != 0;
}

unsigned int alarm(unsigned int seconds)
{
    long r = sig_syscall1(SYS_ALARM, (long)seconds);

    if (r < 0)
        return 0;
    return (unsigned int)r;
}

int pause(void)
{
    long r = sig_syscall1(SYS_PAUSE, 0);

    if (r < 0)
    {
        errno = sig_ret_errno(r);
        return -1;
    }
    return 0;
}
