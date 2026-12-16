#include <stdint.h>
#include <stddef.h>
#include <kernel/net/eth.h>
#include <kernel/net/net_input.h>
#include <kernel/net/net_stack.h>
#include <kernel/net/netdev.h>
#include <kernel/net/ipv4.h>
#include <kernel/tsc.h>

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
    uint8_t f[NET_FRAME_MAX];
    uint32_t k;
    uint64_t rx_us;

    if (dev == NULL)
        return;
    net_poll_rx(dev);
    for (k = 0; k < NET_INPUT_BUDGET; k++)
    {
        int64_t n = net_recv_frame(dev, f, sizeof(f));

        if (n < 0)
            break;
        if (n > (int64_t)sizeof(f))
            continue; /* 截断帧无法处理，丢掉 */
        rx_us = monotonic_us(); /* 入协议栈前打时间戳 */
        net_input_on_frame(dev, f, (uint64_t)n, rx_us);
    }
}
