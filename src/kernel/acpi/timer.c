#include <kernel/idt.h>
#include <kernel/apic.h>
#include <kernel/serial.h>
#include <kernel/timer.h>
#include <kernel/apic.h>
#include <kernel/sched.h>
#include <kernel/signal.h>
#include <kernel/gfx/console.h>
#include <kernel/net/netdev.h>
#include <kernel/net/net_stack.h>

static uint32_t g_timer_hz = APIC_TIMER_DEFAULT_HZ;

volatile uint64_t jiffies;

void handler_spurious(exception_frame_t *frame)
{
    (void)frame;
}

void handler_timer(exception_frame_t *frame)
{
    if (is_bsp())
    {
        uint32_t i;
        uint32_t n;

        jiffies++;
        fb_console_tick();
        n = netdev_count();
        for (i = 0; i < n; i++)
        {
            netdev_t *nd = netdev_get(i);

            net_stack_poll(nd);
        }
    }
    sched_alarm_tick();
    sched_wake_sleepers();
    lapic_eoi();
    signal_deliver_current(frame, 0, 0);
}

void timer_set_hz(uint32_t hz)
{
    if (hz == 0)
        hz = APIC_TIMER_DEFAULT_HZ;
    g_timer_hz = hz;
}

uint32_t timer_hz()
{
    return g_timer_hz;
}

uint64_t jiffies_to_ms(uint64_t jf)
{
    return (jf * 1000ull) / (uint64_t)g_timer_hz;
}

uint64_t ms_to_jiffies(uint64_t ms)
{
    uint64_t jf;

    if (ms == 0)
        return 0;

    jf = (ms * (uint64_t)g_timer_hz) / 1000ull;
    if (jf == 0)
        jf = 1;
    return jf;
}

uint64_t uptime_ms()
{
    return jiffies_to_ms(jiffies);
}

void msleep(uint64_t ms)
{
    if (ms == 0)
        return;
    sched_sleep_jiffies(ms_to_jiffies(ms));
}