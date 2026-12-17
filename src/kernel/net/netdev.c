#include <stdint.h>
#include <stddef.h>
#include <kernel/net/netdev.h>
#include <kernel/string.h>
#include <kernel/memory/pmm.h>
#include <kernel/serial.h>
#include <kernel/spinlock.h>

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

/* ---- 阶段 C/D：内核帧队列 + 收发实现 ---- */

#define NET_RXQ_LEN 32
#define NET_RXQ_MTU 2048
#define NET_RXQ_PAGES ((NET_RXQ_LEN * NET_RXQ_MTU + PAGE_SIZE - 1) / PAGE_SIZE)

/* 每设备一条 FIFO。存储由 alloc_pages 一次性拿（IRQ 安全），
   头尾下标只在持有对应 dev->lock 时碰。 */
typedef struct net_rxq
{
    netdev_t *dev; /* 归属；NULL = 空槽 */
    uint8_t *data; /* NET_RXQ_LEN * 2048 字节 */
    uint16_t len[NET_RXQ_LEN];
    uint32_t head;
    uint32_t tail;
    uint32_t count;
} net_rxq_t;

static net_rxq_t g_rxq[NETDEV_MAX];
static spinlock_t g_rxq_lock = SPINLOCK_INIT;

/* 滴答/慢路径共用：无队列返回 NULL（不分配）；建队列失败也返回 NULL。
   查找+认领+分配全在一个临界区里（PMM 锁只 irqsave，不睡眠），
   锁顺序永远是 g_rxq_lock → g_pmm_lock，不嵌套 dev->lock。 */
static net_rxq_t *net_rxq_get(netdev_t *dev, int create)
{
    uint32_t i;
    net_rxq_t *q = NULL;
    uint64_t base;
    uint64_t flags = spin_lock_irqsave(&g_rxq_lock);

    for (i = 0; i < NETDEV_MAX; i++)
    {
        if (g_rxq[i].dev == dev)
        {
            q = &g_rxq[i];
            break;
        }
    }
    if (q == NULL && create)
    {
        for (i = 0; i < NETDEV_MAX; i++)
        {
            if (g_rxq[i].dev == NULL)
            {
                q = &g_rxq[i];
                break;
            }
        }
    }
    if (q == NULL || q->data != NULL)
    {
        spin_unlock_irqrestore(&g_rxq_lock, flags);
        return q;
    }
    q->dev = dev;
    base = alloc_pages(NET_RXQ_PAGES);
    if (base == PMM_INVALID_ADDR)
    {
        q->dev = NULL;
        spin_unlock_irqrestore(&g_rxq_lock, flags);
        log_failure("NET", "rxq alloc %u pages failed\n",
                    NET_RXQ_PAGES);
        return NULL;
    }
    kernel_memset(q->len, 0, (uint32_t)sizeof(q->len));
    q->data = (uint8_t *)(uintptr_t)base;
    q->head = 0;
    q->tail = 0;
    q->count = 0;
    spin_unlock_irqrestore(&g_rxq_lock, flags);
    return q;
}

/* 队列满时仍需消费描述符（否则环停转）：借一块静态垫片丢弃 */
static uint8_t g_rxq_drop[NET_RXQ_MTU];

/* RX 日志暂存：串口慢 I/O 不能压 dev->lock，先拷出来锁外打。
 * 逐帧日志默认关闭：每行 ~70B、115200 波特率约 6ms，定时器每 tick
 * 最多 4 条就会把 BSP 长时间占在 IRQ 里（键盘/USB 轮询被饿死）。
 * 需要抓包时把 NET_LOG_FRAMES 改成 1 重新编译。 */
#define NET_LOG_FRAMES 0

#if NET_LOG_FRAMES
#define NET_RX_LOG_CAP 4
static uint8_t g_rx_log[NET_RX_LOG_CAP][NET_RXQ_MTU];
static uint64_t g_rx_log_len[NET_RX_LOG_CAP];
static uint32_t g_rx_log_n;

/* 串口包日志：单行紧凑（dir len type src->dst），收发边界各一行。
    只读帧头，无共享状态。 */
static void net_log_frame(char dir, const uint8_t *f, uint64_t n)
{
    if (f == NULL || n < 14)
        return;
    log_success("NET",
                "%c %lluB %02x%02x %02x:%02x:%02x:%02x:%02x:%02x->%02x:%02x:%02x:%02x:%02x:%02x\n",
                dir, (unsigned long long)n, f[12], f[13],
                f[6], f[7], f[8], f[9], f[10], f[11],
                f[0], f[1], f[2], f[3], f[4], f[5]);
}
#endif

int net_send_frame(netdev_t *dev, const void *buf, uint64_t len)
{
    int r;
    uint64_t flags;

    if (dev == NULL || buf == NULL || len == 0 || len > NET_RXQ_MTU)
        return -1;
    if (dev->ops == NULL || dev->ops->xmit == NULL ||
        dev->state != NETDEV_UP)
        return -1;
#if NET_LOG_FRAMES
    net_log_frame('T', (const uint8_t *)buf, len);
#endif
    flags = spin_lock_irqsave(&dev->lock);
    r = dev->ops->xmit(dev, (const uint8_t *)buf, len);
    if (r >= 0)
        dev->tx_packets++;
    else
        dev->tx_dropped++;
    spin_unlock_irqrestore(&dev->lock, flags);
    return r;
}

int net_poll_rx(netdev_t *dev)
{
    net_rxq_t *q;
    uint64_t flags;
    int moved = 0;
#if NET_LOG_FRAMES
    uint32_t i;
#endif

    if (dev == NULL || dev->ops == NULL ||
        dev->ops->recv_poll == NULL || dev->state != NETDEV_UP)
        return 0;
    q = net_rxq_get(dev, 1);
    if (q == NULL || q->data == NULL)
        return 0;
#if NET_LOG_FRAMES
    g_rx_log_n = 0;
#endif
    flags = spin_lock_irqsave(&dev->lock);
    for (;;)
    {
        uint8_t *dst;
        uint64_t olen = 0;
        int full;
        int r;

        full = (q->count >= NET_RXQ_LEN);
        dst = full ? g_rxq_drop
                   : q->data + (uint64_t)q->tail * NET_RXQ_MTU;
        r = dev->ops->recv_poll(dev, dst, NET_RXQ_MTU, &olen);
        if (r <= 0)
            break;
        /* 先收下再打日志：串口慢 I/O，不能压着 dev->lock */
#if NET_LOG_FRAMES
        if (g_rx_log_n < NET_RX_LOG_CAP)
        {
            uint32_t cp = olen < NET_RXQ_MTU ? (uint32_t)olen : NET_RXQ_MTU;

            kernel_memcpy(g_rx_log[g_rx_log_n], dst, cp);
            g_rx_log_len[g_rx_log_n] = olen;
            g_rx_log_n++;
        }
#endif
        if (full || olen == 0 || olen > NET_RXQ_MTU)
        {
            dev->rx_dropped++;
            continue;
        }
        q->len[q->tail] = (uint16_t)olen;
        q->tail = (q->tail + 1) % NET_RXQ_LEN;
        q->count++;
        dev->rx_packets++;
        moved++;
    }
    spin_unlock_irqrestore(&dev->lock, flags);
#if NET_LOG_FRAMES
    for (i = 0; i < g_rx_log_n; i++)
        net_log_frame('R', g_rx_log[i], g_rx_log_len[i]);
#endif
    return moved;
}

int64_t net_recv_frame(netdev_t *dev, void *buf, unsigned long cap)
{
    net_rxq_t *q;
    uint64_t flags;
    uint64_t len;
    uint64_t n;

    if (dev == NULL || buf == NULL || cap == 0)
        return -1;
    q = net_rxq_get(dev, 0);
    if (q == NULL || q->data == NULL)
        return -1;
    flags = spin_lock_irqsave(&dev->lock);
    if (q->count == 0)
    {
        spin_unlock_irqrestore(&dev->lock, flags);
        return -1;
    }
    len = q->len[q->head];
    n = len < cap ? len : cap;
    kernel_memcpy(buf, q->data + (uint64_t)q->head * NET_RXQ_MTU,
                  (uint32_t)n);
    q->head = (q->head + 1) % NET_RXQ_LEN;
    q->count--;
    spin_unlock_irqrestore(&dev->lock, flags);
    return (int64_t)len;
}

int netdev_info_snapshot(csos_netdev_info_t *out, unsigned long cap)
{
    uint64_t flags = spin_lock_irqsave(&g_reg_lock);
    uint32_t i;
    unsigned long n = 0;

    if (out != NULL)
    {
        for (i = 0; i < g_netdev_count && n < cap; i++)
        {
            netdev_t *d = g_netdevs[i];
            csos_netdev_info_t *oi = &out[n];

            if (d == NULL)
                continue;
            kernel_memset(oi, 0, (uint32_t)sizeof(*oi));
            kernel_strncpy(oi->name, d->name, CSOS_NETDEV_NAME_MAX);
            kernel_memcpy(oi->mac, d->mac, NETDEV_MAC_LEN);
            oi->state = (uint8_t)d->state;
            oi->tx_packets = d->tx_packets;
            oi->rx_packets = d->rx_packets;
            oi->tx_dropped = d->tx_dropped;
            oi->rx_dropped = d->rx_dropped;
            n++;
        }
    }
    spin_unlock_irqrestore(&g_reg_lock, flags);
    return (int)n;
}
