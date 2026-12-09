#include <stdint.h>

#include <kernel/tsc.h>
#include <kernel/cpu.h>
#include <kernel/timer.h>

static uint64_t g_tsc_hz;
static uint64_t g_tsc_base;

void tsc_set_hz(uint64_t hz)
{
    g_tsc_hz = hz;
    g_tsc_base = rdtsc();
}

uint64_t tsc_hz()
{
    return g_tsc_hz;
}

uint64_t monotonic_us()
{
    uint64_t c;
    uint64_t q;
    uint64_t r;

    if (g_tsc_hz == 0)
        return uptime_ms() * 1000ull;
    c = rdtsc() - g_tsc_base;
    q = c / g_tsc_hz;
    r = c % g_tsc_hz;
    /* 拆成商和余数，避免 c * 1000000 溢出 64 位 */
    return q * 1000000ull + (r * 1000000ull) / g_tsc_hz;
}
