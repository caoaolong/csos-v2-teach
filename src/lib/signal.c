#include "signal.h"
#include "unistd.h"
#include "errno.h"

static __sighandler_t g_handlers[32];

__sighandler_t signal(int signum, __sighandler_t handler)
{
    __sighandler_t old;

    if (signum <= 0 || signum >= 32)
    {                                                                                                                   
        errno = EINVAL;
        return SIG_ERR;
    }
    old = g_handlers[signum] ? g_handlers[signum] : SIG_DFL;
    g_handlers[signum] = handler;
    return old;
}

int raise(int sig)
{
    __sighandler_t h;

    if (sig <= 0 || sig >= 32)
    {
        errno = EINVAL;
        return -1;
    }
    h = g_handlers[sig];
    if (h == SIG_IGN)
        return 0;
    if (h != SIG_DFL && h != SIG_ERR && h != NULL)
    {
        h(sig);
        return 0;
    }
    if (sig == SIGABRT)
        _exit(128 + 6);
    return 0;
}

int kill(int pid, int sig)
{
    (void)pid;
    if (sig < 0 || sig >= 32)
    {
        errno = EINVAL;
        return -1;
    }
    errno = ENOSYS;
    return -1;
}

int sigaction(int signum, const struct sigaction *act,
              struct sigaction *oldact)
{
    if (signum <= 0 || signum >= 32)
    {
        errno = EINVAL;
        return -1;
    }
    if (oldact != NULL)
    {
        oldact->sa_handler = g_handlers[signum];
        oldact->sa_mask.__val[0] = 0;
        oldact->sa_mask.__val[1] = 0;
        oldact->sa_flags = 0;
        oldact->sa_restorer = NULL;
    }
    if (act != NULL && act->sa_handler != NULL)
        g_handlers[signum] = act->sa_handler;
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
    (void)how;
    (void)set;
    if (oldset != NULL)
        sigemptyset(oldset);
    return 0;
}
