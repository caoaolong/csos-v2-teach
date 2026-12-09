#include <stdint.h>
#include <stddef.h>
#include <kernel/net/arp.h>
#include <kernel/net/netdev.h>
#include <kernel/string.h>
#include <kernel/timer.h>
#include <kernel/serial.h>
#include <kernel/spinlock.h>
#include <arp.h>

typedef struct arp_entry
{
    uint32_t ip_be;
    uint8_t mac[6];
    uint8_t valid;
    uint64_t expiry_ms;
} arp_entry_t;

static arp_entry_t g_arp_table[ARP_TABLE_SIZE];
static uint32_t g_arp_victim;
static spinlock_t g_arp_lock = SPINLOCK_INIT;

void arp_init()
{
    uint64_t flags = spin_lock_irqsave(&g_arp_lock);
    uint32_t i;

    for (i = 0; i < ARP_TABLE_SIZE; i++)
        g_arp_table[i].valid = 0;
    g_arp_victim = 0;
    spin_unlock_irqrestore(&g_arp_lock, flags);
}

int arp_lookup(uint32_t ip_be, uint8_t mac_out[6])
{
    uint64_t flags;
    uint32_t i;
    uint64_t now;
    int r = -1;

    if (mac_out == NULL)
        return -1;
    now = uptime_ms();
    flags = spin_lock_irqsave(&g_arp_lock);
    for (i = 0; i < ARP_TABLE_SIZE; i++)
    {
        if (g_arp_table[i].valid && g_arp_table[i].ip_be == ip_be)
        {
            if (now < g_arp_table[i].expiry_ms)
            {
                uint32_t k;

                for (k = 0; k < 6; k++)
                    mac_out[k] = g_arp_table[i].mac[k];
                r = 0;
            }
            else
            {
                g_arp_table[i].valid = 0; /* 惰性过期 */
            }
            break;
        }
    }
    spin_unlock_irqrestore(&g_arp_lock, flags);
    return r;
}

void arp_learn(uint32_t ip_be, const uint8_t mac[6])
{
    uint64_t flags;
    uint32_t i;
    uint32_t k;

    if (mac == NULL)
        return;
    flags = spin_lock_irqsave(&g_arp_lock);
    for (i = 0; i < ARP_TABLE_SIZE; i++)
    {
        if (g_arp_table[i].valid && g_arp_table[i].ip_be == ip_be)
            break;
    }
    if (i == ARP_TABLE_SIZE)
    {
        for (i = 0; i < ARP_TABLE_SIZE; i++)
        {
            if (!g_arp_table[i].valid)
                break;
        }
        if (i == ARP_TABLE_SIZE)
        {
            i = g_arp_victim % ARP_TABLE_SIZE;
            g_arp_victim++;
        }
    }
    g_arp_table[i].ip_be = ip_be;
    for (k = 0; k < 6; k++)
        g_arp_table[i].mac[k] = mac[k];
    g_arp_table[i].valid = 1;
    g_arp_table[i].expiry_ms = uptime_ms() + ARP_ENTRY_TTL_MS;
    spin_unlock_irqrestore(&g_arp_lock, flags);
}

static void arp_build_request(uint8_t *out, const uint8_t *sha,
                              uint32_t spa_be, uint32_t tpa_be)
{
    uint32_t i;

    for (i = 0; i < 6; i++)
        out[i] = 0xFFu;
    for (i = 0; i < 6; i++)
        out[6 + i] = sha[i];
    out[12] = 0x08;
    out[13] = 0x06;
    out[14] = 0x00;
    out[15] = 0x01;
    out[16] = 0x08;
    out[17] = 0x00;
    out[18] = 6;
    out[19] = 4;
    out[20] = 0x00;
    out[21] = 0x01;
    for (i = 0; i < 6; i++)
        out[22 + i] = sha[i];
    out[28] = (uint8_t)(spa_be >> 24);
    out[29] = (uint8_t)(spa_be >> 16);
    out[30] = (uint8_t)(spa_be >> 8);
    out[31] = (uint8_t)spa_be;
    for (i = 0; i < 6; i++)
        out[32 + i] = 0x00u;
    out[38] = (uint8_t)(tpa_be >> 24);
    out[39] = (uint8_t)(tpa_be >> 16);
    out[40] = (uint8_t)(tpa_be >> 8);
    out[41] = (uint8_t)tpa_be;
    for (i = 42; i < 60; i++)
        out[i] = 0x00u; /* 垫到最小帧长，真网卡会丢 runt */
}

void arp_on_frame(netdev_t *dev, const uint8_t *f, uint64_t n)
{
    uint32_t spa;
    uint32_t tpa;
    uint8_t rep[ARP_FRAME_LEN];
    uint32_t i;

    if (dev == NULL || f == NULL || n < 42)
        return;
    if (f[12] != 0x08 || f[13] != 0x06 || f[14] != 0x00 ||
        f[15] != 0x01 || f[16] != 0x08 || f[17] != 0x00 ||
        f[18] != 6 || f[19] != 4)
        return;
    spa = ((uint32_t)f[28] << 24) | ((uint32_t)f[29] << 16) |
          ((uint32_t)f[30] << 8) | (uint32_t)f[31];
    if (spa != 0)
        arp_learn(spa, f + 22);
    if (f[20] != 0x00 || f[21] != 0x01)
        return;
    tpa = ((uint32_t)f[38] << 24) | ((uint32_t)f[39] << 16) |
          ((uint32_t)f[40] << 8) | (uint32_t)f[41];
    if (tpa != NETCFG_OUR_IP)
        return;
    for (i = 0; i < 6; i++)
        rep[i] = f[22 + i];
    for (i = 0; i < 6; i++)
        rep[6 + i] = dev->mac[i];
    rep[12] = 0x08;
    rep[13] = 0x06;
    rep[14] = 0x00;
    rep[15] = 0x01;
    rep[16] = 0x08;
    rep[17] = 0x00;
    rep[18] = 6;
    rep[19] = 4;
    rep[20] = 0x00;
    rep[21] = 0x02;
    for (i = 0; i < 6; i++)
        rep[22 + i] = dev->mac[i];
    rep[28] = (uint8_t)(NETCFG_OUR_IP >> 24);
    rep[29] = (uint8_t)(NETCFG_OUR_IP >> 16);
    rep[30] = (uint8_t)(NETCFG_OUR_IP >> 8);
    rep[31] = (uint8_t)NETCFG_OUR_IP;
    for (i = 0; i < 6; i++)
        rep[32 + i] = f[22 + i];
    rep[38] = f[28];
    rep[39] = f[29];
    rep[40] = f[30];
    rep[41] = f[31];
    for (i = 42; i < ARP_FRAME_LEN; i++)
        rep[i] = 0x00u; /* 垫到最小帧长，真网卡会丢 runt */
    if (net_send_frame(dev, rep, sizeof(rep)) < 0)
        log_failure("ARP", "reply send failed\n");
}

#define ARP_TICK_BUDGET 32

void arp_tick(netdev_t *dev)
{
    uint8_t f[2048];
    uint32_t k;

    if (dev == NULL)
        return;
    for (k = 0; k < ARP_TICK_BUDGET; k++)
    {
        int64_t n = net_recv_frame(dev, f, sizeof(f));

        if (n < 0)
            break;
        if (n >= 42 && f[12] == 0x08 && f[13] == 0x06)
            arp_on_frame(dev, f, (uint64_t)n);
    }
}

int arp_resolve(struct netdev *dev, uint32_t ip_be, uint8_t mac_out[6])
{
    uint8_t req[ARP_FRAME_LEN];
    uint8_t ans[2048];
    uint64_t start;
    uint64_t last_send;
    uint32_t i;
    uint32_t k;

    if (dev == NULL || mac_out == NULL)
        return -1;
    if (arp_lookup(ip_be, mac_out) == 0)
        return 0;
    arp_build_request(req, dev->mac, NETCFG_OUR_IP, ip_be);
    if (net_send_frame(dev, req, sizeof(req)) < 0)
        return -1;

    start = uptime_ms();
    last_send = start;
    for (i = 0; i < 3000000u; i++)
    {
        net_poll_rx(dev);
        for (k = 0; k < ARP_TICK_BUDGET; k++)
        {
            int64_t n = net_recv_frame(dev, ans, sizeof(ans));

            if (n < 0)
                break;
            if (n >= 42 && ans[12] == 0x08 && ans[13] == 0x06)
                arp_on_frame(dev, ans, (uint64_t)n);
        }
        if (arp_lookup(ip_be, mac_out) == 0)
            return 0;
        if (uptime_ms() - start >= ARP_RESOLVE_TIMEOUT_MS)
        {
            log_failure("ARP", "resolve: timeout after %llu ms, %u iters\n",
                        (unsigned long long)(uptime_ms() - start), i);
            break;
        }
        if (uptime_ms() - last_send >= ARP_RESOLVE_RETRY_MS)
        {
            last_send = uptime_ms();
            if (net_send_frame(dev, req, sizeof(req)) < 0)
                return -1;
        }
        if ((i & 0xFFFu) == 0)
            __asm__ volatile("pause");
    }
    return -1;
}

int arp_table_snapshot(csos_arpent_t *out, unsigned long cap)
{
    uint64_t flags;
    uint32_t i;
    uint32_t k;
    unsigned long n = 0;

    if (out == NULL)
        return 0;
    flags = spin_lock_irqsave(&g_arp_lock);
    {
        uint64_t now = uptime_ms();

        for (i = 0; i < ARP_TABLE_SIZE && n < cap; i++)
        {
            if (!g_arp_table[i].valid)
                continue;
            if (now >= g_arp_table[i].expiry_ms)
            {
                g_arp_table[i].valid = 0;
                continue;
            }
            out[n].ip = g_arp_table[i].ip_be;
            for (k = 0; k < 6; k++)
                out[n].mac[k] = g_arp_table[i].mac[k];
            out[n]._pad[0] = 0;
            out[n]._pad[1] = 0;
            n++;
        }
    }
    spin_unlock_irqrestore(&g_arp_lock, flags);
    return (int)n;
}
