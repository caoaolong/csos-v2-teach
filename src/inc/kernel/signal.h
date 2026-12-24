#ifndef CSOS_KERNEL_SIGNAL_H
#define CSOS_KERNEL_SIGNAL_H

#include <stdint.h>
#include <signal_abi.h>
#include <kernel/idt.h>

#define SIGNAL_FRAME_MAX 8

struct task;

typedef struct signal_action
{
    __sighandler_t handler;
    uint64_t mask;
    uint32_t flags;
    uint32_t reserved;
    void (*restorer)(void);
} signal_action_t;

typedef struct signal_frame
{
    exception_frame_t frame;
    uint64_t blocked;
    uint64_t syscall_num;
    uint32_t restart;
    uint32_t reserved;
} signal_frame_t;

typedef struct signal_state
{
    uint64_t pending;
    uint64_t blocked;
    signal_action_t actions[CSOS_SIGNAL_NSIG];
    int32_t pending_pid[CSOS_SIGNAL_NSIG];
    int32_t pending_code[CSOS_SIGNAL_NSIG];
    int32_t pending_status[CSOS_SIGNAL_NSIG];
    uint32_t frame_depth;
    uint32_t reserved;
    signal_frame_t frames[SIGNAL_FRAME_MAX];
} signal_state_t;

signal_state_t *signal_state_alloc(void);
void signal_state_free(signal_state_t *st);

int signal_init_task(struct task *t);
int signal_fork_task(struct task *child, struct task *parent);
void signal_release_task(struct task *t);
void signal_reset_on_exec(struct task *t);

int signal_do_kill(int pid, int sig);
int signal_do_sigaction(int signum, uint64_t uact, uint64_t uold);
int signal_do_sigprocmask(int how, uint64_t uset, uint64_t uold);
int signal_do_sigreturn(exception_frame_t *frame);
int signal_do_sigpending(uint64_t uset);
int signal_deliver_current(exception_frame_t *frame, uint64_t syscall_num,
                           int interrupted);
int signal_pending_interrupt(void);
int signal_send_current(int sig, int code);

#endif
