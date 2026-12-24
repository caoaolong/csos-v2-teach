#ifndef CSOS_SIGNAL_H
#define CSOS_SIGNAL_H

#ifdef __cplusplus
extern "C" {
#endif

#include <signal_abi.h>

__sighandler_t signal(int signum, __sighandler_t handler);
int raise(int sig);
int kill(int pid, int sig);
int sigaction(int signum, const struct sigaction *act,
              struct sigaction *oldact);
int sigemptyset(sigset_t *set);
int sigfillset(sigset_t *set);
int sigaddset(sigset_t *set, int signum);
int sigdelset(sigset_t *set, int signum);
int sigprocmask(int how, const sigset_t *set, sigset_t *oldset);
int sigpending(sigset_t *set);
int sigismember(const sigset_t *set, int signum);
unsigned int alarm(unsigned int seconds);
int pause(void);

#ifdef __cplusplus
}
#endif

#endif
