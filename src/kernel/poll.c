#include <kernel/poll.h>
#include <kernel/sched.h>
#include <kernel/timer.h>
#include <kernel/spinlock.h>

#define POLL_WAITERS_MAX 64

static spinlock_t g_poll_lock = SPINLOCK_INIT;
static uint32_t g_poll_seq;
static task_t *g_poll_waiters[POLL_WAITERS_MAX];

uint32_t poll_seq_snapshot(void)
{
    uint64_t flags = spin_lock_irqsave(&g_poll_lock);
    uint32_t seq = g_poll_seq;

    spin_unlock_irqrestore(&g_poll_lock, flags);
    return seq;
}

void poll_notify(void)
{
    uint64_t flags;
    int i;

    flags = spin_lock_irqsave(&g_poll_lock);
    g_poll_seq++;
    for (i = 0; i < POLL_WAITERS_MAX; i++)
    {
        task_t *t = g_poll_waiters[i];

        if (t != NULL)
        {
            g_poll_waiters[i] = NULL;
            sched_wake_task(t);
        }
    }
    spin_unlock_irqrestore(&g_poll_lock, flags);
}

int poll_wait_sleep(uint32_t seq, int timeout_ms)
{
    task_t *t = sched_current();
    uint64_t flags;
    int slot = -1;
    int i;

    if (t == NULL || t->is_idle)
    {
        if (timeout_ms > 0)
            msleep((uint64_t)timeout_ms);
        else
            yield();
        return 0;
    }

    flags = spin_lock_irqsave(&g_poll_lock);
    if (g_poll_seq != seq)
    {
        spin_unlock_irqrestore(&g_poll_lock, flags);
        return 1;
    }
    for (i = 0; i < POLL_WAITERS_MAX; i++)
    {
        if (g_poll_waiters[i] == NULL)
        {
            slot = i;
            break;
        }
    }
    if (slot < 0)
    {
        spin_unlock_irqrestore(&g_poll_lock, flags);
        if (timeout_ms > 0)
            msleep((uint64_t)timeout_ms);
        else
            yield();
        return 0;
    }
    g_poll_waiters[slot] = t;
    if (timeout_ms < 0)
        sched_block();
    else
        sched_sleep_prepare(ms_to_jiffies((uint64_t)timeout_ms));
    spin_unlock_irqrestore(&g_poll_lock, flags);

    yield();

    flags = spin_lock_irqsave(&g_poll_lock);
    if (g_poll_waiters[slot] == t)
        g_poll_waiters[slot] = NULL;
    spin_unlock_irqrestore(&g_poll_lock, flags);
    return 0;
}
