#include <kernel/signal.h>
#include <kernel/sched.h>
#include <kernel/uaccess.h>
#include <kernel/memory/heap.h>
#include <kernel/string.h>
#include <abi.h>

#define SIG_BIT(sig) (1ULL << ((unsigned)(sig) - 1u))
#define SIGNAL_VALID_MASK ((1ULL << (CSOS_SIGNAL_NSIG - 1)) - 1ULL)
#define SIGNAL_UNBLOCKABLE (SIG_BIT(SIGKILL) | SIG_BIT(SIGSTOP))
#define SIGNAL_BLOCKABLE (SIGNAL_VALID_MASK & ~SIGNAL_UNBLOCKABLE)
#define SIGNAL_FORCE_MASK (SIG_BIT(SIGKILL) | SIG_BIT(SIGSTOP))

signal_state_t *signal_state_alloc(void)
{
    signal_state_t *st = (signal_state_t *)kmalloc(sizeof(signal_state_t));

    if (st != NULL)
        kernel_memset(st, 0, (uint32_t)sizeof(*st));
    return st;
}

void signal_state_free(signal_state_t *st)
{
    if (st != NULL)
        kfree(st);
}

int signal_init_task(struct task *t)
{
    if (t == NULL)
        return -1;
    signal_state_free(t->sig);
    t->sig = signal_state_alloc();
    return t->sig != NULL ? 0 : -1;
}

int signal_fork_task(struct task *child, struct task *parent)
{
    signal_state_t *st;
    uint32_t i;

    if (child == NULL)
        return -1;
    st = signal_state_alloc();
    if (st == NULL)
        return -1;
    if (parent != NULL && parent->sig != NULL)
    {
        st->blocked = parent->sig->blocked;
        for (i = 1; i < CSOS_SIGNAL_NSIG; i++)
            st->actions[i] = parent->sig->actions[i];
    }
    child->sig = st;
    return 0;
}

void signal_release_task(struct task *t)
{
    if (t == NULL)
        return;
    signal_state_free(t->sig);
    t->sig = NULL;
}

void signal_reset_on_exec(struct task *t)
{
    uint32_t i;

    if (t == NULL || t->sig == NULL)
        return;
    for (i = 1; i < CSOS_SIGNAL_NSIG; i++)
    {
        if (t->sig->actions[i].handler == SIG_IGN)
            continue;
        kernel_memset(&t->sig->actions[i], 0,
                      (uint32_t)sizeof(t->sig->actions[i]));
    }
    t->sig->pending = 0;
    for (i = 0; i < CSOS_SIGNAL_NSIG; i++)
    {
        t->sig->pending_pid[i] = 0;
        t->sig->pending_code[i] = 0;
        t->sig->pending_status[i] = 0;
    }
    t->sig->blocked &= SIGNAL_BLOCKABLE;
    t->sig->frame_depth = 0;
}

static uint64_t sigset_to_mask(const sigset_t *set)
{
    return ((uint64_t)set->__val[0] & SIGNAL_VALID_MASK) & ~SIGNAL_UNBLOCKABLE;
}

static void action_from_abi(const struct sigaction *in, signal_action_t *out)
{
    out->handler = in->sa_handler;
    out->mask = sigset_to_mask(&in->sa_mask);
    out->flags = (uint32_t)in->sa_flags;
    out->restorer = in->sa_restorer;
}

static void action_to_abi(const signal_action_t *in, struct sigaction *out)
{
    kernel_memset(out, 0, (uint32_t)sizeof(*out));
    out->sa_handler = in->handler;
    out->sa_mask.__val[0] = (unsigned long)in->mask;
    out->sa_mask.__val[1] = 0;
    out->sa_flags = (int)in->flags;
    out->sa_restorer = in->restorer;
}

int signal_do_kill(int pid, int sig)
{
    if (sig < 0 || sig >= CSOS_SIGNAL_NSIG)
        return -EINVAL;
    return sched_signal_send(pid, sig);
}

int signal_send_current(int sig, int code)
{
    task_t *cur = sched_current();

    if (cur == NULL || cur->is_idle)
        return -ESRCH;
    return sched_signal_send_info(cur->pid, sig, 0, code, 0);
}

int signal_do_sigpending(uint64_t uset)
{
    task_t *cur = sched_current();
    sigset_t kset;

    if (cur == NULL)
        return -ESRCH;
    kernel_memset(&kset, 0, (uint32_t)sizeof(kset));
    if (cur->sig != NULL)
        kset.__val[0] = (unsigned long)cur->sig->pending;
    if (copy_to_user(uset, &kset, sizeof(kset)) != 0)
        return -EFAULT;
    return 0;
}

int signal_do_sigaction(int signum, uint64_t uact, uint64_t uold)
{
    struct sigaction kact;
    struct sigaction kold;
    task_t *cur;
    int has_act = uact != 0;
    int has_old = uold != 0;

    if (signum <= 0 || signum >= CSOS_SIGNAL_NSIG)
        return -EINVAL;
    if (signum == SIGKILL || signum == SIGSTOP)
        return -EINVAL;
    cur = sched_current();
    if (cur == NULL)
        return -ESRCH;
    if (has_act)
    {
        if (copy_from_user(&kact, uact, sizeof(kact)) != 0)
            return -EFAULT;
        if (kact.sa_handler == SIG_ERR)
            return -EINVAL;
    }
    if (cur->sig == NULL)
    {
        if (!has_act && !has_old)
            return 0;
        cur->sig = signal_state_alloc();
        if (cur->sig == NULL)
            return -ENOMEM;
    }
    if (has_old)
    {
        action_to_abi(&cur->sig->actions[signum], &kold);
        if (copy_to_user(uold, &kold, sizeof(kold)) != 0)
            return -EFAULT;
    }
    if (has_act)
        action_from_abi(&kact, &cur->sig->actions[signum]);
    return 0;
}

int signal_do_sigprocmask(int how, uint64_t uset, uint64_t uold)
{
    sigset_t kset;
    sigset_t kold;
    task_t *cur;
    uint64_t old;
    uint64_t mask;
    uint64_t next;

    if (how != SIG_BLOCK && how != SIG_UNBLOCK && how != SIG_SETMASK)
        return -EINVAL;
    cur = sched_current();
    if (cur == NULL)
        return -ESRCH;
    if (uset != 0 && copy_from_user(&kset, uset, sizeof(kset)) != 0)
        return -EFAULT;
    if (cur->sig == NULL)
    {
        if (uset == 0 && uold == 0)
            return 0;
        cur->sig = signal_state_alloc();
        if (cur->sig == NULL)
            return -ENOMEM;
    }
    old = cur->sig->blocked;
    if (uold != 0)
    {
        kernel_memset(&kold, 0, (uint32_t)sizeof(kold));
        kold.__val[0] = (unsigned long)old;
        if (copy_to_user(uold, &kold, sizeof(kold)) != 0)
            return -EFAULT;
    }
    if (uset != 0)
    {
        mask = sigset_to_mask(&kset);
        if (how == SIG_BLOCK)
            next = old | mask;
        else if (how == SIG_UNBLOCK)
            next = old & ~mask;
        else
            next = mask;
        cur->sig->blocked = next & SIGNAL_BLOCKABLE;
    }
    return 0;
}

static int signal_default_ignored(int sig)
{
    switch (sig)
    {
    case SIGCHLD:
    case SIGCONT:
        return 1;
    default:
        return 0;
    }
}

static int signal_next_deliverable(uint64_t pending, uint64_t blocked)
{
    uint64_t mask = pending & SIGNAL_VALID_MASK;
    uint64_t deliver = (mask & ~blocked) | (mask & SIGNAL_FORCE_MASK);
    int sig;

    if (deliver == 0)
        return 0;
    for (sig = 1; sig < CSOS_SIGNAL_NSIG; sig++)
    {
        if ((deliver & SIG_BIT(sig)) != 0)
            return sig;
    }
    return 0;
}

static int signal_syscall_restartable(uint64_t syscall_num)
{
    switch (syscall_num)
    {
    case SYS_READ:
    case SYS_WRITE:
    case SYS_WAIT:
    case SYS_POLL:
        return 1;
    default:
        return 0;
    }
}

int signal_pending_interrupt(void)
{
    task_t *cur = sched_current();
    signal_state_t *st;
    uint64_t mask;
    int sig;

    if (cur == NULL || cur->is_idle || cur->sig == NULL)
        return 0;
    st = cur->sig;
    mask = st->pending & SIGNAL_VALID_MASK;
    mask = (mask & ~st->blocked) | (mask & SIGNAL_FORCE_MASK);
    for (sig = 1; sig < CSOS_SIGNAL_NSIG; sig++)
    {
        if ((mask & SIG_BIT(sig)) == 0)
            continue;
        if (sig == SIGKILL)
            return 1;
        if (st->actions[sig].handler == SIG_IGN)
            continue;
        if (st->actions[sig].handler == SIG_DFL &&
            signal_default_ignored(sig))
            continue;
        return 1;
    }
    return 0;
}

static int signal_setup_handler(task_t *cur, exception_frame_t *frame,
                                int sig, const signal_action_t *action,
                                uint64_t syscall_num, int interrupted,
                                int info_pid, int info_code, int info_status)
{
    signal_state_t *st = cur->sig;
    signal_frame_t *sf;
    uint64_t restorer;
    uint64_t sp;
    uint64_t handler;
    uint64_t extra = 0;
    uint64_t info_addr = 0;
    uint64_t uctx_addr = 0;
    uint32_t use_siginfo = (action->flags & SA_SIGINFO) != 0;

    if (st == NULL || action == NULL || action->restorer == NULL)
        return -1;
    if (st->frame_depth >= SIGNAL_FRAME_MAX)
        return -1;
    handler = (uint64_t)(uintptr_t)action->handler;
    restorer = (uint64_t)(uintptr_t)action->restorer;
    if (!user_range_ok(handler, 1) || !user_range_ok(restorer, 1))
        return -1;
    if (use_siginfo)
        extra = ((sizeof(siginfo_t) + 15u) & ~15ULL) +
                ((sizeof(ucontext_t) + 15u) & ~15ULL);
    if (frame->rsp < 128u + 16u + extra)
        return -1;
    /* 保留被中断代码的 128 字节 red zone，再按 SysV ABI 摆好返回地址：
     * handler 入口处 rsp % 16 == 8，[rsp] 为 restorer。 */
    sp = (frame->rsp - 128u) & ~0xFULL;
    sp -= extra;
    sp -= 8u;
    if (copy_to_user(sp, &restorer, sizeof(restorer)) != 0)
        return -1;
    if (use_siginfo)
    {
        siginfo_t info;
        ucontext_t uc;
        uint64_t info_sz = (sizeof(siginfo_t) + 15u) & ~15ULL;

        kernel_memset(&info, 0, (uint32_t)sizeof(info));
        info.si_signo = sig;
        info.si_code = info_code;
        info.si_pid = info_pid;
        info.si_uid = 0;
        info.si_status = info_status;
        kernel_memset(&uc, 0, (uint32_t)sizeof(uc));
        uc.uc_mcontext.gregs[REG_R8] = (greg_t)frame->r8;
        uc.uc_mcontext.gregs[REG_R9] = (greg_t)frame->r9;
        uc.uc_mcontext.gregs[REG_R10] = (greg_t)frame->r10;
        uc.uc_mcontext.gregs[REG_R11] = (greg_t)frame->r11;
        uc.uc_mcontext.gregs[REG_R12] = (greg_t)frame->r12;
        uc.uc_mcontext.gregs[REG_R13] = (greg_t)frame->r13;
        uc.uc_mcontext.gregs[REG_R14] = (greg_t)frame->r14;
        uc.uc_mcontext.gregs[REG_R15] = (greg_t)frame->r15;
        uc.uc_mcontext.gregs[REG_RDI] = (greg_t)frame->rdi;
        uc.uc_mcontext.gregs[REG_RSI] = (greg_t)frame->rsi;
        uc.uc_mcontext.gregs[REG_RBP] = (greg_t)frame->rbp;
        uc.uc_mcontext.gregs[REG_RBX] = (greg_t)frame->rbx;
        uc.uc_mcontext.gregs[REG_RDX] = (greg_t)frame->rdx;
        uc.uc_mcontext.gregs[REG_RAX] = (greg_t)frame->rax;
        uc.uc_mcontext.gregs[REG_RCX] = (greg_t)frame->rcx;
        uc.uc_mcontext.gregs[REG_RSP] = (greg_t)frame->rsp;
        uc.uc_mcontext.gregs[REG_RIP] = (greg_t)frame->rip;
        uc.uc_mcontext.gregs[REG_EFL] = (greg_t)frame->rflags;
        uc.uc_mcontext.gregs[REG_CSGSFS] = (greg_t)frame->cs;
        info_addr = sp + 8u;
        uctx_addr = info_addr + info_sz;
        if (copy_to_user(info_addr, &info, sizeof(info)) != 0)
            return -1;
        if (copy_to_user(uctx_addr, &uc, sizeof(uc)) != 0)
            return -1;
    }

    sf = &st->frames[st->frame_depth];
    sf->frame = *frame;
    sf->blocked = st->blocked;
    sf->syscall_num = syscall_num;
    sf->restart = (interrupted != 0 &&
                   (action->flags & SA_RESTART) != 0 &&
                   signal_syscall_restartable(syscall_num))
                      ? 1u
                      : 0u;
    st->frame_depth++;

    {
        uint64_t add = action->mask & SIGNAL_BLOCKABLE;

        if ((action->flags & SA_NODEFER) == 0)
            add |= SIG_BIT(sig);
        st->blocked = (st->blocked | add) & SIGNAL_BLOCKABLE;
    }

    frame->rsp = sp;
    frame->rip = handler;
    frame->rdi = (uint64_t)sig;
    frame->rsi = info_addr;
    frame->rdx = uctx_addr;
    frame->rax = 0;
    return 0;
}

int signal_deliver_current(exception_frame_t *frame, uint64_t syscall_num,
                           int interrupted)
{
    task_t *cur;

    if (frame == NULL || (frame->cs & 3) != 3)
        return 0;
    cur = sched_current();
    if (cur == NULL || cur->is_idle || cur->pgdir == NULL || cur->sig == NULL)
        return 0;
    if (cur->state == TASK_STOPPED)
        return 0;

    for (;;)
    {
        signal_state_t *st = cur->sig;
        int sig = signal_next_deliverable(st->pending, st->blocked);
        signal_action_t action;
        uint64_t bit;
        int info_pid;
        int info_code;
        int info_status;

        if (sig == 0)
            return 0;
        bit = SIG_BIT(sig);
        info_pid = st->pending_pid[sig];
        info_code = st->pending_code[sig];
        info_status = st->pending_status[sig];
        (void)__sync_fetch_and_and(&st->pending, ~bit);
        action = st->actions[sig];

        if (sig == SIGKILL)
            task_exit_current_signal(SIGKILL);
        if (action.handler == SIG_IGN)
            continue;
        if (action.handler == SIG_DFL)
        {
            if (signal_default_ignored(sig))
                continue;
            if (sig == SIGSTOP || sig == SIGTSTP)
            {
                sched_stop_current(sig);
                return 0;
            }
            task_exit_current_signal(sig);
        }
        if (signal_setup_handler(cur, frame, sig, &action, syscall_num,
                                 interrupted, info_pid, info_code,
                                 info_status) != 0)
            task_exit_current_signal(SIGSEGV);
        if ((action.flags & SA_RESETHAND) != 0)
            kernel_memset(&st->actions[sig], 0,
                          (uint32_t)sizeof(st->actions[sig]));
        return 0;
    }
}

int signal_do_sigreturn(exception_frame_t *frame)
{
    task_t *cur = sched_current();
    signal_state_t *st;
    signal_frame_t *sf;

    if (cur == NULL || cur->sig == NULL || frame == NULL)
        return -1;
    st = cur->sig;
    if (st->frame_depth == 0 || st->frame_depth > SIGNAL_FRAME_MAX)
        return -1;
    st->frame_depth--;
    sf = &st->frames[st->frame_depth];
    st->blocked = sf->blocked & SIGNAL_BLOCKABLE;
    *frame = sf->frame;
    if (sf->restart)
    {
        if (frame->rip >= 2)
            frame->rip -= 2;
        frame->rax = sf->syscall_num;
    }
    return 0;
}
