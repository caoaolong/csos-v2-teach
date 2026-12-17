#include <kernel/net/net_stack.h>

#include <kernel/net/dhcp.h>
#include <kernel/net/net_input.h>

static void net_stack_method_init(cs_net_stack_t *self)
{
    cs_eth_init(&self->eth);
    cs_arp_init(&self->arp);
    cs_ipv4_init(&self->ipv4);
    cs_icmp_init(&self->icmp);
    cs_udp_init(&self->udp);
    cs_tcp_init(&self->tcp);
    dhcp_init();
}

static void net_stack_method_input(cs_net_stack_t *self, netdev_t *dev,
                                   uint8_t *frame, uint64_t len,
                                   uint64_t rx_us)
{
    self->eth.input(&self->eth, dev, frame, len, rx_us);
}

static void net_stack_method_poll(cs_net_stack_t *self, netdev_t *dev)
{
    (void)self;
    net_input_tick(dev);
}

cs_net_stack_t g_net_stack = {
    .init = net_stack_method_init,
    .input = net_stack_method_input,
    .poll = net_stack_method_poll,
};

void net_stack_init(void)
{
    g_net_stack.init(&g_net_stack);
}

void net_stack_input(netdev_t *dev, uint8_t *frame, uint64_t len,
                     uint64_t rx_us)
{
    g_net_stack.input(&g_net_stack, dev, frame, len, rx_us);
}

void net_stack_poll(netdev_t *dev)
{
    g_net_stack.poll(&g_net_stack, dev);
}
