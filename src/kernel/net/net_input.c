#include <stdint.h>
#include <stddef.h>
#include <kernel/net/net_input.h>
#include <kernel/net/netdev.h>
#include <kernel/net/arp.h>
#include <kernel/net/ipv4.h>

void net_input_on_frame(netdev_t *dev, uint8_t *f, uint64_t n)
{
    uint16_t type;

    if (dev == NULL || f == NULL || n < ETH_HDR_LEN)
        return;
    type = net_rd16(f + 12);
    if (type == ETH_TYPE_ARP)
        arp_on_frame(dev, f, n);
    else if (type == ETH_TYPE_IPV4)
        ipv4_on_frame(dev, f, n);
}

void net_input_tick(netdev_t *dev)
{
    uint8_t f[NET_FRAME_MAX];
    uint32_t k;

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
        net_input_on_frame(dev, f, (uint64_t)n);
    }
}
