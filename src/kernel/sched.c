#include <kernel/sched.h>
#include <kernel/signal.h>
#include <kernel/cred.h>
#include <kernel/user.h>
#include <kernel/memory/heap.h>
#include <kernel/memory/pmm.h>
#include <kernel/memory/vmm.h>
#include <kernel/fd.h>
#include <kernel/tss.h>
#include <kernel/string.h>
#include <kernel/serial.h>
#include <kernel/gdt.h>
#include <kernel/apic.h>
#include <kernel/timer.h>
#include <kernel/spinlock.h>
#include <abi.h>
#include <sys/wait.h>

#define SCHED_MAX_CPUS 256

typedef struct cpu_runqueue
{
    task_t *head;
    task_t *tail;
    spinlock_t lock;
} cpu_runqueue_t;

static task_t g_idle[SCHED_MAX_CPUS];
static task_t *g_current[SCHED_MAX_CPUS];
static cpu_runqueue_t g_rq[SCHED_MAX_CPUS];

static int g_sched_on;
static task_t *g_sleep_head;
static spinlock_t g_sched_lock = SPINLOCK_INIT;
static unsigned g_rr_create;
/* 换栈前暂存的 prev：必须等 RSP 切到 next 之后才能 on_cpu=0/入队，
 * 否则另一核 steal 会与本核共用同一内核栈（双跑 → 野 RIP / #UD） */
static task_t *g_switch_prev[SCHED_MAX_CPUS];

task_t *g_init_task = NULL;
static int g_next_pid = 1;
static task_t *g_all_tasks = NULL;

static void all_link_locked(task_t *t)
{
    t->all_next = g_all_tasks;
    g_all_tasks = t;
}

static void all_unlink_locked(task_t *t)
{
    task_t **pp = &g_all_tasks;

    while (*pp != NULL && *pp != t)
        pp = &(*pp)->all_next;
    if (*pp != NULL)
        *pp = t->all_next;
    t->all_next = NULL;
}

static unsigned cpu_index()
{
    /* LAPIC 未映射前一律按 BSP 槽位（与 vmm_cpu_slot 同策略）：早期
     * 缺页处理会经 sched_current 走到这里，不能让它先撞上 lapic_halt */
    if (!lapic_ready())
        return 0;
    return (unsigned)(lapic_id() & 0xFFu);
}

task_t *sched_current()
{
    return g_current[cpu_index()];
}

static void rq_init(unsigned cpu)
{
    g_rq[cpu].head = NULL;
    g_rq[cpu].tail = NULL;
    spin_lock_init(&g_rq[cpu].lock);
}

static void idle_init(task_t *idle)
{
    idle->rsp = 0;
    idle->next = NULL;
    idle->sleep_next = NULL;
    idle->entry = NULL;
    idle->name = "idle";
    idle->stack_page = NULL;
    idle->state = TASK_READY;
    idle->wake_jiffies = 0;
    idle->on_ready = 0;
    idle->on_cpu = 1;
    idle->is_idle = 1;
    idle->pinned = 0;
    idle->cpu = 0;
    fpu_state_init(idle->fpu);
    cred_init_task(idle);
}

static void ready_enqueue_locked(unsigned cpu, task_t *t)
{
    if (t == NULL || t->is_idle || t->on_ready)
        return;

    t->cpu = (uint8_t)cpu;
    t->next = NULL;
    if (g_rq[cpu].tail != NULL)
        g_rq[cpu].tail->next = t;
    else
        g_rq[cpu].head = t;
    g_rq[cpu].tail = t;
    t->on_ready = 1;
}

static void ready_enqueue(unsigned cpu, task_t *t)
{
    uint64_t flags;

    flags = spin_lock_irqsave(&g_rq[cpu].lock);
    ready_enqueue_locked(cpu, t);
    spin_unlock_irqrestore(&g_rq[cpu].lock, flags);
}

static task_t *ready_dequeue_locked(unsigned cpu)
{
    task_t *t;

    t = g_rq[cpu].head;
    if (t == NULL)
        return NULL;

    g_rq[cpu].head = t->next;
    if (g_rq[cpu].head == NULL)
        g_rq[cpu].tail = NULL;
    t->next = NULL;
    t->on_ready = 0;
    return t;
}

static task_t *ready_dequeue_local(unsigned cpu)
{
    task_t *t;
    uint64_t flags;

    flags = spin_lock_irqsave(&g_rq[cpu].lock);
    t = ready_dequeue_locked(cpu);
    spin_unlock_irqrestore(&g_rq[cpu].lock, flags);
    return t;
}

static task_t *rq_steal_one(unsigned thief)
{
    unsigned i;

    for (i = 1; i < SCHED_MAX_CPUS; i++)
    {
        unsigned victim = (thief + i) % SCHED_MAX_CPUS;
        task_t *t;
        uint64_t flags;

        if (g_current[victim] == NULL)
            continue;

        flags = spin_lock_irqsave(&g_rq[victim].lock);
        if (g_rq[victim].head != NULL && g_rq[victim].head->pinned)
        {
            spin_unlock_irqrestore(&g_rq[victim].lock, flags);
            continue;
        }
        t = ready_dequeue_locked(victim);
        spin_unlock_irqrestore(&g_rq[victim].lock, flags);
        if (t != NULL)
            return t;
    }
    return NULL;
}

static unsigned pick_create_cpu()
{
    unsigned start;
    unsigned i;

    start = __sync_fetch_and_add(&g_rr_create, 1);
    for (i = 0; i < SCHED_MAX_CPUS; i++)
    {
        unsigned cpu = (start + i) % SCHED_MAX_CPUS;

        if (g_current[cpu] != NULL)
            return cpu;
    }
    return cpu_index();
}

static void sleep_enqueue(task_t *t)
{
    t->sleep_next = g_sleep_head;
    g_sleep_head = t;
}

static void task_bootstrap()
{
    void (*fn)(void);

    fn = current->entry;
    if (fn)
        fn();

    fput_string("[SCHED] task '%s' returned\n",
                current->name ? current->name : "?");
    for (;;)
        __asm__ volatile("hlt");
}

void init_sched()
{
    unsigned cpu = cpu_index();
    unsigned i;

    init_fpu();

    for (i = 0; i < SCHED_MAX_CPUS; i++)
    {
        g_current[i] = NULL;
        g_switch_prev[i] = NULL;
        rq_init(i);
    }

    g_sleep_head = NULL;
    g_rr_create = 0;

    idle_init(&g_idle[cpu]);
    g_current[cpu] = &g_idle[cpu];
    g_sched_on = 1;
    spin_lock_init(&g_sched_lock);

    log_success("SCHED", "per-CPU runqueue ready\n");
}

void sched_cpu_init()
{
    unsigned cpu = cpu_index();

    init_fpu();
    idle_init(&g_idle[cpu]);
    g_current[cpu] = &g_idle[cpu];
}

task_t *task_create_ex(void (*entry)(void), const char *name, int pinned)
{
    task_t *t;
    uint8_t *stack;
    uintptr_t top;
    exception_frame_t *f;
    unsigned target;

    if (!g_sched_on || entry == NULL)
        return NULL;

    t = (task_t *)kmalloc(sizeof(task_t));
    if (t == NULL)
        return NULL;

    stack = (uint8_t *)alloc_page();
    if (stack == NULL)
    {
        kfree(t);
        return NULL;
    }

    kernel_memset(stack, 0, (uint32_t)PAGE_SIZE);
    kernel_memset(t, 0, sizeof(*t));
    fpu_state_init(t->fpu);
    cred_init_task(t);

    top = (uintptr_t)stack + (uintptr_t)PAGE_SIZE;
    f = (exception_frame_t *)(top - sizeof(exception_frame_t));
    kernel_memset(f, 0, sizeof(*f));

    t->entry = entry;
    t->name = name ? name : "?";
    t->stack_page = stack;
    t->state = TASK_READY;
    t->sleep_next = NULL;
    t->next = NULL;
    t->on_ready = 0;
    t->on_cpu = 0;
    t->is_idle = 0;
    t->pinned = pinned ? 1 : 0;
    t->pid = __sync_fetch_and_add(&g_next_pid, 1);
    t->parent = sched_current();
    t->pgdir = NULL;
    t->kstack_page = NULL;
    t->kstack_top = 0;

    f->rip = (uint64_t)(uintptr_t)task_bootstrap;
    f->cs = KERNEL_CODE_SEG;
    f->rflags = 0x202;
    f->rsp = top - 8;
    f->ss = KERNEL_DATA_SEG;

    t->rsp = (uint64_t)(uintptr_t)f;

    target = t->pinned ? cpu_index() : pick_create_cpu();
    t->cpu = (uint8_t)target;
    {
        uint64_t flags = spin_lock_irqsave(&g_sched_lock);

        all_link_locked(t);
        spin_unlock_irqrestore(&g_sched_lock, flags);
    }
    ready_enqueue(target, t);

    return t;
}

task_t *task_create(void (*entry)(void), const char *name)
{
    return task_create_ex(entry, name, 0);
}

task_t *task_create_pinned(void (*entry)(void), const char *name)
{
    return task_create_ex(entry, name, 1);
}

void sched_wake_sleepers()
{
    task_t **pp;
    task_t *t;
    uint64_t flags;

    flags = spin_lock_irqsave(&g_sched_lock);
    pp = &g_sleep_head;
    while (*pp != NULL)
    {
        t = *pp;
        if (jiffies >= t->wake_jiffies)
        {
            *pp = t->sleep_next;
            t->sleep_next = NULL;
            t->state = TASK_READY;
            if (!t->on_cpu)
                ready_enqueue((unsigned)t->cpu, t);
        }
        else
        {
            pp = &t->sleep_next;
        }
    }
    spin_unlock_irqrestore(&g_sched_lock, flags);
}

void sched_sleep_prepare(uint64_t jf)
{
    uint64_t flags;
    task_t *cur;

    if (jf == 0 || !g_sched_on)
        return;

    cur = sched_current();
    if (cur == NULL || cur->is_idle)
        return;

    flags = spin_lock_irqsave(&g_sched_lock);
    cur->wake_jiffies = jiffies + jf;
    cur->state = TASK_SLEEPING;
    sleep_enqueue(cur);
    spin_unlock_irqrestore(&g_sched_lock, flags);
}

void sched_sleep_jiffies(uint64_t jf)
{
    if (jf == 0 || !g_sched_on)
        return;
    sched_sleep_prepare(jf);
    yield();
}

void sched_block()
{
    uint64_t flags;
    task_t *cur;

    cur = sched_current();
    if (cur == NULL || cur->is_idle)
        return;

    flags = spin_lock_irqsave(&g_sched_lock);
    cur->state = TASK_BLOCKED;
    spin_unlock_irqrestore(&g_sched_lock, flags);
}

static void wake_task_locked(task_t *t)
{
    if (t == NULL || t->is_idle)
        return;
    if (t->state == TASK_SLEEPING)
    {
        task_t **pp = &g_sleep_head;

        while (*pp != NULL && *pp != t)
            pp = &(*pp)->sleep_next;
        if (*pp == t)
        {
            *pp = t->sleep_next;
            t->sleep_next = NULL;
        }
        t->state = TASK_READY;
        if (!t->on_cpu)
            ready_enqueue((unsigned)t->cpu, t);
    }
    else if (t->state == TASK_BLOCKED)
    {
        t->state = TASK_READY;
        if (!t->on_cpu)
            ready_enqueue((unsigned)t->cpu, t);
    }
}

void sched_wake_task(task_t *t)
{
    uint64_t flags;

    if (t == NULL || t->is_idle)
        return;

    flags = spin_lock_irqsave(&g_sched_lock);
    wake_task_locked(t);
    spin_unlock_irqrestore(&g_sched_lock, flags);
}

static void signal_mark_locked(task_t *t, int sig, int sender_pid,
                               int code, int status)
{
    if (t == NULL || t->sig == NULL || sig <= 0 ||
        sig >= CSOS_SIGNAL_NSIG)
        return;
    t->sig->pending_pid[sig] = sender_pid;
    t->sig->pending_code[sig] = code;
    t->sig->pending_status[sig] = status;
    (void)__sync_fetch_and_or(&t->sig->pending,
                              1ULL << (unsigned)(sig - 1));
}

static void signal_clear_stop_pending_locked(task_t *t)
{
    uint64_t stop_mask;

    if (t == NULL || t->sig == NULL)
        return;
    stop_mask = (1ULL << (SIGSTOP - 1)) | (1ULL << (SIGTSTP - 1));
    (void)__sync_fetch_and_and(&t->sig->pending, ~stop_mask);
    t->sig->pending_pid[SIGSTOP] = 0;
    t->sig->pending_code[SIGSTOP] = 0;
    t->sig->pending_status[SIGSTOP] = 0;
    t->sig->pending_pid[SIGTSTP] = 0;
    t->sig->pending_code[SIGTSTP] = 0;
    t->sig->pending_status[SIGTSTP] = 0;
}

static int signal_parent_allows_job_notify(task_t *child)
{
    task_t *parent = child != NULL ? child->parent : NULL;

    if (parent == NULL || parent->sig == NULL)
        return 0;
    return (parent->sig->actions[SIGCHLD].flags & SA_NOCLDSTOP) == 0;
}

static void signal_notify_parent_job_locked(task_t *child, int code,
                                            int status)
{
    task_t *parent;
    int notify;

    if (child == NULL)
        return;
    parent = child->parent;
    if (parent == NULL)
        return;
    notify = signal_parent_allows_job_notify(child);
    if (notify)
        signal_mark_locked(parent, SIGCHLD, child->pid, code, status);
    if (parent->wait_child)
    {
        parent->wait_child = 0;
        if (notify || parent->sig != NULL)
            wake_task_locked(parent);
    }
    else if (notify)
        wake_task_locked(parent);
}

static int signal_send_one_locked(task_t *t, int sig, int sender_pid,
                                  int code, int status)
{
    if (t == NULL || t->is_idle || t->pgdir == NULL)
        return -ESRCH;
    if (sig == 0)
        return 0;
    if (t->sig == NULL)
        return -ENOMEM;

    if (sig == SIGCONT)
    {
        /* SIGCONT 丢弃尚未投递的停止信号，并恢复被停止的任务 */
        signal_clear_stop_pending_locked(t);
        signal_mark_locked(t, sig, sender_pid, code, status);
        if (t->state == TASK_STOPPED)
        {
            t->state = TASK_READY;
            t->stop_signal = 0;
            t->stop_reported = 0;
            t->continued_event = 1;
            if (!t->on_cpu)
                ready_enqueue((unsigned)t->cpu, t);
            signal_notify_parent_job_locked(t, CLD_CONTINUED, SIGCONT);
        }
        else
        {
            wake_task_locked(t);
        }
        return 0;
    }

    if (sig == SIGKILL && t->state == TASK_STOPPED)
    {
        /* 停止态收到 SIGKILL 必须重新入队执行终止路径 */
        t->state = TASK_READY;
        t->stop_signal = 0;
        t->stop_reported = 0;
        if (!t->on_cpu)
            ready_enqueue((unsigned)t->cpu, t);
    }

    signal_mark_locked(t, sig, sender_pid, code, status);
    wake_task_locked(t);
    return 0;
}

int sched_signal_send_info(int pid, int sig, int sender_pid, int code,
                           int status)
{
    task_t *t = NULL;
    uint64_t flags;
    int rc = -ESRCH;

    if (sig < 0 || sig >= CSOS_SIGNAL_NSIG)
        return -EINVAL;
    if (pid <= 0)
        return -ESRCH;

    flags = spin_lock_irqsave(&g_sched_lock);
    for (t = g_all_tasks; t != NULL; t = t->all_next)
    {
        if (t->pid == pid)
            break;
    }
    if (t != NULL)
        rc = signal_send_one_locked(t, sig, sender_pid, code, status);
    spin_unlock_irqrestore(&g_sched_lock, flags);
    return rc;
}

int sched_signal_send_pgrp(int pgrp, int sig, int sender_pid, int code)
{
    task_t *t;
    uint64_t flags;
    int matched = 0;

    if (sig < 0 || sig >= CSOS_SIGNAL_NSIG)
        return -EINVAL;
    if (pgrp <= 0)
        return -ESRCH;
    flags = spin_lock_irqsave(&g_sched_lock);
    for (t = g_all_tasks; t != NULL; t = t->all_next)
    {
        if (t->is_idle || t->pgdir == NULL || t->pgid != pgrp)
            continue;
        if (signal_send_one_locked(t, sig, sender_pid, code, 0) == 0)
            matched = 1;
    }
    spin_unlock_irqrestore(&g_sched_lock, flags);
    return matched ? 0 : -ESRCH;
}

int sched_signal_send(int pid, int sig)
{
    task_t *cur = sched_current();
    task_t *t;
    uint64_t flags;
    int sender = cur != NULL ? cur->pid : 0;
    int rc = -ESRCH;

    if (sig < 0 || sig >= CSOS_SIGNAL_NSIG)
        return -EINVAL;
    if (pid > 0)
        return sched_signal_send_info(pid, sig, sender, SI_USER, 0);

    flags = spin_lock_irqsave(&g_sched_lock);
    if (pid == 0)
    {
        int pgrp = cur != NULL ? cur->pgid : 0;
        int matched = 0;

        if (pgrp > 0)
        {
            for (t = g_all_tasks; t != NULL; t = t->all_next)
            {
                if (t->is_idle || t->pgdir == NULL || t->pgid != pgrp)
                    continue;
                if (signal_send_one_locked(t, sig, sender, SI_USER, 0) == 0)
                    matched = 1;
            }
        }
        rc = matched ? 0 : -ESRCH;
    }
    else if (pid == -1)
    {
        int matched = 0;

        for (t = g_all_tasks; t != NULL; t = t->all_next)
        {
            if (t->is_idle || t->pgdir == NULL || t->pid <= 1)
                continue;
            if (signal_send_one_locked(t, sig, sender, SI_USER, 0) == 0)
                matched = 1;
        }
        rc = matched ? 0 : -ESRCH;
    }
    else
    {
        int pgrp = -pid;
        int matched = 0;

        for (t = g_all_tasks; t != NULL; t = t->all_next)
        {
            if (t->is_idle || t->pgdir == NULL || t->pgid != pgrp)
                continue;
            if (signal_send_one_locked(t, sig, sender, SI_USER, 0) == 0)
                matched = 1;
        }
        rc = matched ? 0 : -ESRCH;
    }
    spin_unlock_irqrestore(&g_sched_lock, flags);
    return rc;
}

int sched_pgrp_exists(int pgrp)
{
    task_t *t;
    uint64_t flags;
    int found = 0;

    if (pgrp <= 0)
        return 0;
    flags = spin_lock_irqsave(&g_sched_lock);
    for (t = g_all_tasks; t != NULL; t = t->all_next)
    {
        if (!t->is_idle && t->pgdir != NULL && t->pgid == pgrp)
        {
            found = 1;
            break;
        }
    }
    spin_unlock_irqrestore(&g_sched_lock, flags);
    return found;
}

int sched_setpgid(int pid, int pgid)
{
    task_t *cur = sched_current();
    task_t *t = NULL;
    task_t *it;
    uint64_t flags;
    int rc = 0;

    if (cur == NULL || cur->pgdir == NULL)
        return -ESRCH;
    if (pid < 0 || pgid < 0)
        return -EINVAL;
    if (pid == 0)
        pid = cur->pid;
    if (pgid == 0)
        pgid = pid;
    if (pid <= 0 || pgid <= 0)
        return -EINVAL;

    flags = spin_lock_irqsave(&g_sched_lock);
    for (t = g_all_tasks; t != NULL; t = t->all_next)
    {
        if (t->pid == pid)
            break;
    }
    if (t == NULL || t->is_idle || t->pgdir == NULL ||
        t->state == TASK_ZOMBIE)
        rc = -ESRCH;
    else if (t != cur && t->parent != cur)
        rc = -EPERM;
    else if (t->sid != cur->sid)
        rc = -EPERM;
    else if (t->pid == t->sid)
        rc = -EPERM;
    else if (pgid != t->pid)
    {
        int found = 0;

        for (it = g_all_tasks; it != NULL; it = it->all_next)
        {
            if (!it->is_idle && it->pgdir != NULL && it->pgid == pgid &&
                it->sid == cur->sid)
            {
                found = 1;
                break;
            }
        }
        if (!found)
            rc = -EPERM;
    }
    if (rc == 0)
        t->pgid = pgid;
    spin_unlock_irqrestore(&g_sched_lock, flags);
    return rc;
}

int sched_getpgid(int pid)
{
    task_t *cur = sched_current();
    task_t *t;
    uint64_t flags;
    int rc;

    if (pid < 0)
        return -EINVAL;
    if (pid == 0)
        pid = cur != NULL ? cur->pid : 0;
    if (pid <= 0)
        return -ESRCH;
    flags = spin_lock_irqsave(&g_sched_lock);
    for (t = g_all_tasks; t != NULL; t = t->all_next)
    {
        if (t->pid == pid && !t->is_idle && t->pgdir != NULL)
            break;
    }
    rc = t != NULL ? t->pgid : -ESRCH;
    spin_unlock_irqrestore(&g_sched_lock, flags);
    return rc;
}

int sched_getpgrp(void)
{
    task_t *cur = sched_current();

    if (cur == NULL || cur->pgdir == NULL)
        return -ESRCH;
    return cur->pgid;
}

int sched_setsid(void)
{
    task_t *cur = sched_current();
    uint64_t flags;
    int rc;

    if (cur == NULL || cur->pgdir == NULL)
        return -ESRCH;
    flags = spin_lock_irqsave(&g_sched_lock);
    if (cur->pgid == cur->pid)
        rc = -EPERM;
    else
    {
        cur->sid = cur->pid;
        cur->pgid = cur->pid;
        rc = cur->sid;
    }
    spin_unlock_irqrestore(&g_sched_lock, flags);
    return rc;
}

int sched_getsid(int pid)
{
    task_t *cur = sched_current();
    task_t *t;
    uint64_t flags;
    int rc;

    if (pid < 0)
        return -EINVAL;
    if (pid == 0)
        pid = cur != NULL ? cur->pid : 0;
    if (pid <= 0)
        return -ESRCH;
    flags = spin_lock_irqsave(&g_sched_lock);
    for (t = g_all_tasks; t != NULL; t = t->all_next)
    {
        if (t->pid == pid && !t->is_idle && t->pgdir != NULL)
            break;
    }
    rc = t != NULL ? t->sid : -ESRCH;
    spin_unlock_irqrestore(&g_sched_lock, flags);
    return rc;
}

void sched_stop_current(int sig)
{
    task_t *cur = sched_current();
    task_t *parent;
    task_t *wake = NULL;
    uint64_t flags;
    int notify;

    if (cur == NULL || cur->is_idle || cur->pgdir == NULL)
        return;
    if (sig != SIGSTOP && sig != SIGTSTP)
        sig = SIGSTOP;
    flags = spin_lock_irqsave(&g_sched_lock);
    if (cur->state == TASK_ZOMBIE)
    {
        spin_unlock_irqrestore(&g_sched_lock, flags);
        return;
    }
    cur->state = TASK_STOPPED;
    cur->stop_signal = sig;
    cur->stop_reported = 0;
    parent = cur->parent;
    if (parent != NULL)
    {
        notify = signal_parent_allows_job_notify(cur);
        if (notify)
        {
            signal_mark_locked(parent, SIGCHLD, cur->pid, CLD_STOPPED, sig);
            wake = parent;
        }
        if (parent->wait_child)
        {
            parent->wait_child = 0;
            wake = parent;
        }
    }
    spin_unlock_irqrestore(&g_sched_lock, flags);
    if (wake != NULL)
        sched_wake_task(wake);
}

void sched_alarm_tick(void)
{
    task_t *t;
    uint64_t now = uptime_ms();
    uint64_t flags = spin_lock_irqsave(&g_sched_lock);

    for (t = g_all_tasks; t != NULL; t = t->all_next)
    {
        if (t->is_idle || t->pgdir == NULL || t->alarm_at_ms == 0 ||
            now < t->alarm_at_ms)
            continue;
        t->alarm_at_ms = 0;
        signal_mark_locked(t, SIGALRM, 0, SI_KERNEL, 0);
        wake_task_locked(t);
    }
    spin_unlock_irqrestore(&g_sched_lock, flags);
}

void sched_unblock(task_t *t)
{
    uint64_t flags;

    if (t == NULL || t->is_idle)
        return;

    flags = spin_lock_irqsave(&g_sched_lock);
    if (t->state == TASK_BLOCKED)
    {
        t->state = TASK_READY;
        if (!t->on_cpu)
            ready_enqueue((unsigned)t->cpu, t);
    }
    spin_unlock_irqrestore(&g_sched_lock, flags);
}

uint64_t schedule_from_irq(exception_frame_t *frame)
{
    unsigned cpu;
    task_t *cur;
    task_t *next;
    uint64_t irqf;
    uint64_t next_rsp;

    if (!g_sched_on || frame == NULL)
        return (uint64_t)(uintptr_t)frame;

    cpu = cpu_index();
    cur = g_current[cpu];
    if (cur == NULL)
        return (uint64_t)(uintptr_t)frame;

    irqf = irq_save();
    cur->rsp = (uint64_t)(uintptr_t)frame;
    g_switch_prev[cpu] = NULL;

    /* 先选 next，不把仍在本栈上的 cur 入队——入队窗口内会被 steal 双跑 */
    next = ready_dequeue_local(cpu);
    if (next == NULL)
        next = rq_steal_one(cpu);
    if (next == NULL)
    {
        if (!cur->is_idle && cur->state == TASK_READY)
            next = cur;
        else
            next = &g_idle[cpu];
    }

    if (next != cur)
    {
        g_switch_prev[cpu] = cur;
        /* 任务切换时保存/恢复 FPU（SSE/x87）现场；内核自身不用浮点，
         * 用户态 XMM 寄存器只能靠这里跨任务隔离 */
        fpu_save(cur->fpu);
        fpu_restore(next->fpu);
        if (!next->is_idle)
        {
            next->on_cpu = 1;
            next->cpu = (uint8_t)cpu;
        }

        {
            uint64_t *root = next->pgdir != NULL ? next->pgdir
                                                : vmm_master_pml4();

            vmm_switch_active(root);
            if (next->kstack_top != 0)
                tss_set_rsp0(next->kstack_top);
        }
        g_current[cpu] = next;
    }

    next_rsp = next->rsp;
    irq_restore(irqf);
    return next_rsp;
}

void schedule_tail(void)
{
    unsigned cpu = cpu_index();
    task_t *prev = g_switch_prev[cpu];
    uint64_t flags;
    int requeue;

    g_switch_prev[cpu] = NULL;
    if (prev == NULL || prev->is_idle)
        return;

    /* 此刻已在 next 的内核栈上，放开 prev 供其他核steal 才安全 */
    flags = spin_lock_irqsave(&g_sched_lock);
    prev->on_cpu = 0;
    requeue = (prev->state == TASK_READY);
    spin_unlock_irqrestore(&g_sched_lock, flags);
    if (requeue)
        ready_enqueue(cpu, prev);
}

void yield()
{
    __asm__ volatile("int %0" : : "i"(SCHED_YIELD_VECTOR));
}

void handler_yield(exception_frame_t *frame)
{
    signal_deliver_current(frame, 0, 0);
}

task_t *task_alloc_fork(exception_frame_t *frame)
{
    task_t *parent = sched_current();
    task_t *t;
    uint8_t *kstack;
    exception_frame_t *f;

    if (parent == NULL || parent->pgdir == NULL || frame == NULL)
        return NULL;
    t = (task_t *)kmalloc(sizeof(task_t));
    if (t == NULL)
        return NULL;
    kstack = (uint8_t *)alloc_pages(USER_KSTACK_PAGES);
    if (kstack == NULL)
    {
        kfree(t);
        return NULL;
    }
    kernel_memset(kstack, 0, (uint32_t)USER_KSTACK_SIZE);
    kernel_memset(t, 0, sizeof(*t));
    cred_copy(t, parent);
    if (signal_fork_task(t, parent) != 0)
    {
        kfree(t);
        free_pages((uint64_t)(uintptr_t)kstack, USER_KSTACK_PAGES);
        return NULL;
    }
    fpu_save(parent->fpu);
    kernel_memcpy(t->fpu, parent->fpu, FPU_STATE_SIZE);
    f = (exception_frame_t *)(kstack + USER_KSTACK_SIZE - sizeof(*f));
    *f = *frame;
    f->rax = 0;
    t->rsp = (uint64_t)(uintptr_t)f;
    t->name = parent->name;
    t->kstack_page = kstack;
    t->kstack_top = (uint64_t)(uintptr_t)kstack + USER_KSTACK_SIZE;
    t->pid = __sync_fetch_and_add(&g_next_pid, 1);
    t->pgid = parent->pgid > 0 ? parent->pgid : t->pid;
    t->sid = parent->sid > 0 ? parent->sid : t->pgid;
    t->parent = parent;
    t->state = TASK_READY;
    /* pinned 不世袭：钉核只是创建者的落点要求，不是 fork 子进程的
     * 遗传属性；否则以 init 为根的整棵进程树会被永远钉死在 BSP 上 */
    t->pinned = 0;
    t->cpu = parent->cpu;
    return t;
}

void task_abort_fork(task_t *t)
{
    if (t == NULL)
        return;
    signal_release_task(t);
    user_mmap_release(t);
    user_img_release(t);
    if (t->kstack_page != NULL)
        free_pages((uint64_t)(uintptr_t)t->kstack_page, USER_KSTACK_PAGES);
    kfree(t);
}

void task_enqueue(task_t *t)
{
    uint64_t flags;

    if (t == NULL)
        return;
    flags = spin_lock_irqsave(&g_sched_lock);
    all_link_locked(t);
    spin_unlock_irqrestore(&g_sched_lock, flags);
    /* 新进程入队落点：未钉核者按轮询挑一核（与 task_create 同策略），
     * 让 fork 出的负载能真正分散到 AP 上去 */
    if (!t->pinned)
        t->cpu = (uint8_t)pick_create_cpu();
    ready_enqueue((unsigned)t->cpu, t);
}

static void task_destroy(task_t *z)
{
    signal_release_task(z);
    user_mmap_release(z);
    user_img_release(z);
    if (z->pgdir != NULL)
        vmm_free_user_pml4(z->pgdir, USER_IMAGE_BASE, USER_IMAGE_END);
    fd_table_cleanup(z);
    if (z->kstack_page != NULL)
        free_pages((uint64_t)(uintptr_t)z->kstack_page, USER_KSTACK_PAGES);
    kfree(z);
}

const char *sched_task_image_name(task_t *t)
{
    const char *p;
    const char *base;

    if (t == NULL)
        return "?";
    p = t->img_path;
    if (p == NULL)
        return t->name != NULL ? t->name : "?";
    base = p;
    while (*p != '\0')
    {
        if (*p == '/')
            base = p + 1;
        p++;
    }
    if (*base == '\0')
        return t->name != NULL ? t->name : "?";
    return base;
}

static void task_exit_finish(int wait_status, int code, int sig)
    __attribute__((noreturn));

static void task_exit_finish(int wait_status, int code, int sig)
{
    task_t *cur = sched_current();
    task_t *parent;
    task_t *it;
    task_t *wake = NULL;
    uint64_t flags;

    if (cur == NULL || cur->is_idle)
        for (;;)
            __asm__ volatile("hlt");
    flags = spin_lock_irqsave(&g_sched_lock);
    cur->state = TASK_ZOMBIE;
    /* 统一为 Linux 风格 wait status：正常退出为 exit_code << 8；
     * 用户态异常杀死的负退出码按 SIGSEGV(11) 信号终止表示。 */
    cur->exit_code = wait_status;

    for (it = g_all_tasks; it != NULL; it = it->all_next)
        if (it->parent == cur)
            it->parent = (cur == g_init_task) ? NULL : g_init_task;
    parent = cur->parent;
    if (parent != NULL)
    {
        if (parent->wait_child)
        {
            parent->wait_child = 0;
            wake = parent;
        }
        if (parent->sig != NULL)
        {
            parent->sig->pending_pid[SIGCHLD] = cur->pid;
            parent->sig->pending_code[SIGCHLD] = CLD_EXITED;
            parent->sig->pending_status[SIGCHLD] =
                (cur->exit_code >> 8) & 0xff;
            (void)__sync_fetch_and_or(&parent->sig->pending,
                                      1ULL << (unsigned)(SIGCHLD - 1));
            wake = parent;
        }
    }
    spin_unlock_irqrestore(&g_sched_lock, flags);

    fd_table_cleanup(cur);

    if (sig != 0)
        log_failure("USER", "task '%s' pid=%d killed by signal %d\n",
                    sched_task_image_name(cur), cur->pid, sig);
    else if (code == 0)
        log_success("USER", "task '%s' pid=%d exit(%d)\n",
                    sched_task_image_name(cur), cur->pid, code);
    else
        log_failure("USER", "task '%s' pid=%d exit(%d)\n",
                    sched_task_image_name(cur), cur->pid, code);
    if (wake != NULL)
        sched_wake_task(wake);
    for (;;)
        yield();
}

void task_exit_current(int code)
{
    int wait_status;

    if (code < 0)
        wait_status = 11 & 0x7f;
    else
        wait_status = (code & 0xff) << 8;
    task_exit_finish(wait_status, code, 0);
}

void task_exit_current_signal(int sig)
{
    int s = sig & 0x7f;

    if (s == 0)
        s = SIGKILL;
    task_exit_finish(s, -s, s);
}

static int wait_child_matches(task_t *cur, task_t *it, int target_pid)
{
    if (it == NULL || it->parent != cur)
        return 0;
    if (target_pid > 0)
        return it->pid == target_pid;
    if (target_pid == 0)
        return it->pgid == cur->pgid;
    if (target_pid == -1)
        return 1;
    return it->pgid == -target_pid;
}

static task_t *wait_take_zombie(task_t *cur, int target_pid, int *has_child_out)
{
    task_t *prev = NULL;
    task_t *it;
    task_t *z = NULL;
    int has_child = 0;

    for (it = g_all_tasks; it != NULL; prev = it, it = it->all_next)
    {
        if (!wait_child_matches(cur, it, target_pid))
            continue;
        has_child = 1;
        if (it->state == TASK_ZOMBIE)
        {
            z = it;
            if (prev != NULL)
                prev->all_next = it->all_next;
            else
                g_all_tasks = it->all_next;
            z->all_next = NULL;
            break;
        }
    }
    if (has_child_out != NULL)
        *has_child_out = has_child;
    return z;
}

int sched_wait_reap(int target_pid, int options, int *pid_out, int *code_out)
{
    task_t *cur = sched_current();
    task_t *z;
    task_t *it;
    int has_child = 0;
    int nohang = (options & WNOHANG) != 0;
    int untraced = (options & WUNTRACED) != 0;
    int continued = (options & WCONTINUED) != 0;
    uint64_t flags;

    if (cur == NULL || pid_out == NULL || code_out == NULL)
        return -1;
    flags = spin_lock_irqsave(&g_sched_lock);
    z = wait_take_zombie(cur, target_pid, &has_child);
    if (z != NULL)
    {
        cur->wait_child = 0;
        spin_unlock_irqrestore(&g_sched_lock, flags);
        *pid_out = z->pid;
        *code_out = z->exit_code;
        task_destroy(z);
        return *pid_out;
    }
    if (untraced)
    {
        for (it = g_all_tasks; it != NULL; it = it->all_next)
        {
            if (!wait_child_matches(cur, it, target_pid))
                continue;
            if (it->state != TASK_STOPPED || it->stop_reported)
                continue;
            it->stop_reported = 1;
            cur->wait_child = 0;
            *pid_out = it->pid;
            *code_out = ((it->stop_signal & 0xff) << 8) | 0x7f;
            spin_unlock_irqrestore(&g_sched_lock, flags);
            return *pid_out;
        }
    }
    if (continued)
    {
        for (it = g_all_tasks; it != NULL; it = it->all_next)
        {
            if (!wait_child_matches(cur, it, target_pid))
                continue;
            if (!it->continued_event)
                continue;
            it->continued_event = 0;
            cur->wait_child = 0;
            *pid_out = it->pid;
            *code_out = 0xffff;
            spin_unlock_irqrestore(&g_sched_lock, flags);
            return *pid_out;
        }
    }
    if (z == NULL)
    {
        if (!has_child)
        {
            spin_unlock_irqrestore(&g_sched_lock, flags);
            return -1;
        }
        if (nohang)
        {
            /* 无阻塞模式：有子进程但暂无僵尸可收，不睡眠直接返回 0 */
            spin_unlock_irqrestore(&g_sched_lock, flags);
            return 0;
        }
        cur->wait_child = 1;
        cur->wake_jiffies = jiffies + 1;
        cur->state = TASK_SLEEPING;
        sleep_enqueue(cur);
        spin_unlock_irqrestore(&g_sched_lock, flags);
        return 0;
    }
}

void sched_set_init_task(task_t *t)
{
    uint64_t flags;

    if (t == NULL)
        return;
    flags = spin_lock_irqsave(&g_sched_lock);
    g_init_task = t;
    t->pid = 1;
    t->pgid = 1;
    t->sid = 1;
    if (g_next_pid <= 1)
        g_next_pid = 2;
    spin_unlock_irqrestore(&g_sched_lock, flags);
}
