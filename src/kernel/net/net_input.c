#include <stdint.h>
#include <stddef.h>
#include <kernel/net/eth.h>
#include <kernel/net/net_input.h>
#include <kernel/net/net_stack.h>
#include <kernel/net/netdev.h>
#include <kernel/net/ipv4.h>
#include <kernel/net/dhcp.h>
#include <kernel/net/tcp.h>
#include <kernel/tsc.h>
#include <kernel/spinlock.h>

static spinlock_t g_net_input_lock = SPINLOCK_INIT;
static uint8_t g_net_input_frame[NET_FRAME_MAX];

static uint16_t eth_method_type(cs_eth_t *self, const uint8_t *frame)
{
    (void)self;
    return net_rd16(frame + 12);
}

static void eth_method_input(cs_eth_t *self, netdev_t *dev, uint8_t *frame,
                             uint64_t len, uint64_t rx_us)
{
    uint16_t type;

    (void)self;
    if (dev == NULL || frame == NULL || len < ETH_HDR_LEN)
        return;

    type = self->type(self, frame);
    if (type == ETH_TYPE_ARP)
        g_arp.input(&g_arp, dev, frame, len);
    else if (type == ETH_TYPE_IPV4)
        g_ipv4.input(&g_ipv4, dev, frame, len, rx_us);
}

void cs_eth_init(cs_eth_t *self)
{
    self->type = eth_method_type;
    self->input = eth_method_input;
}

uint16_t eth_type(const uint8_t *frame)
{
    return g_eth.type(&g_eth, frame);
}

void eth_on_frame(netdev_t *dev, uint8_t *frame, uint64_t len,
                  uint64_t rx_us)
{
    g_eth.input(&g_eth, dev, frame, len, rx_us);
}

void net_input_on_frame(netdev_t *dev, uint8_t *f, uint64_t n,
                        uint64_t rx_us)
{
    net_stack_input(dev, f, n, rx_us);
}

void net_input_tick(netdev_t *dev)
{
    uint32_t k;
    uint64_t rx_us;
    uint64_t lock_flags;

    if (dev == NULL)
        return;
    /* 串行化收帧路径：同一个静态帧缓冲不能被定时器中断/其他 CPU 的
     * net_input_tick 重入覆盖；回调内部没有再次调用 net_input_tick。 */
    lock_flags = spin_lock_irqsave(&g_net_input_lock);
    net_poll_rx(dev);
    for (k = 0; k < NET_INPUT_BUDGET; k++)
    {
        int64_t n = net_recv_frame(dev, g_net_input_frame,
                                   sizeof(g_net_input_frame));

        if (n < 0)
            break;
        if (n > (int64_t)sizeof(g_net_input_frame))
            continue; /* 截断帧无法处理，丢掉 */
        rx_us = monotonic_us(); /* 入协议栈前打时间戳 */
        net_input_on_frame(dev, g_net_input_frame, (uint64_t)n, rx_us);
    }
    tcp_tick();
    dhcp_tick();
    spin_unlock_irqrestore(&g_net_input_lock, lock_flags);
}
