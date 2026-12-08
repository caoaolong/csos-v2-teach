#include <stdint.h>
#include <stddef.h>
#include <kernel/net/netdev.h>
#include <kernel/string.h>

static netdev_t *g_netdevs[NETDEV_MAX];
static uint32_t g_netdev_count;
static spinlock_t g_reg_lock = SPINLOCK_INIT;

/* 持锁时调用的内部查找；netdev_register 已持锁，避免同一把锁重入 */
static netdev_t *find_unlocked(const char *name)
{
    uint32_t i;

    if (name == NULL)
        return NULL;
    for (i = 0; i < g_netdev_count; i++)
    {
        if (kernel_strcmp(g_netdevs[i]->name, name) == 0)
            return g_netdevs[i];
    }
    return NULL;
}

void netdev_registry_init(void)
{
    uint32_t i;
    uint64_t flags = spin_lock_irqsave(&g_reg_lock);

    for (i = 0; i < NETDEV_MAX; i++)
        g_netdevs[i] = NULL;
    g_netdev_count = 0;
    spin_unlock_irqrestore(&g_reg_lock, flags);
}

int netdev_register(netdev_t *dev)
{
    uint64_t flags;

    if (dev == NULL || dev->name[0] == '\0' || dev->state == NETDEV_UNINIT)
        return -1;
    flags = spin_lock_irqsave(&g_reg_lock);
    if (g_netdev_count >= NETDEV_MAX || find_unlocked(dev->name) != NULL)
    {
        spin_unlock_irqrestore(&g_reg_lock, flags);
        return -1;
    }
    g_netdevs[g_netdev_count++] = dev;
    spin_unlock_irqrestore(&g_reg_lock, flags);
    return 0;
}

netdev_t *netdev_get(int idx)
{
    netdev_t *dev;
    uint64_t flags = spin_lock_irqsave(&g_reg_lock);

    dev = (idx >= 0 && (uint32_t)idx < g_netdev_count) ? g_netdevs[idx] : NULL;
    spin_unlock_irqrestore(&g_reg_lock, flags);
    return dev;
}

netdev_t *netdev_find(const char *name)
{
    netdev_t *dev;
    uint64_t flags = spin_lock_irqsave(&g_reg_lock);

    dev = find_unlocked(name);
    spin_unlock_irqrestore(&g_reg_lock, flags);
    return dev;
}

uint32_t netdev_count(void)
{
    uint32_t n;
    uint64_t flags = spin_lock_irqsave(&g_reg_lock);

    n = g_netdev_count;
    spin_unlock_irqrestore(&g_reg_lock, flags);
    return n;
}

/* ---- 以下为阶段 A 的接口占位，收发实现留给阶段 2/C/D ---- */

int net_send_frame(netdev_t *dev, const void *buf, uint64_t len)
{
    (void)dev;
    (void)buf;
    (void)len;
    return -1; /* 阶段 C：填 TX 描述符、写 TDT、轮询 DD */
}

int net_poll_rx(netdev_t *dev)
{
    (void)dev;
    return 0; /* 阶段 C：把 RX 环上 DD 置位的帧搬进内核帧队列 */
}

int64_t net_recv_frame(netdev_t *dev, void *buf, uint64_t cap)
{
    (void)dev;
    (void)buf;
    (void)cap;
    return -1; /* 阶段 D：从内核帧队列取一帧 */
}
