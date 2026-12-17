#ifndef CSOS_NET_STACK_H
#define CSOS_NET_STACK_H

#include <stdint.h>

#include <kernel/net/arp.h>
#include <kernel/net/eth.h>
#include <kernel/net/icmp.h>
#include <kernel/net/ipv4.h>
#include <kernel/net/netdev.h>
#include <kernel/net/tcp.h>
#include <kernel/net/udp.h>

typedef struct cs_net_stack cs_net_stack_t;

/* 网络协议栈组合根：持有各层单例，并统一初始化和收帧入口。 */
struct cs_net_stack
{
    cs_eth_t eth;
    cs_arp_t arp;
    cs_ipv4_t ipv4;
    cs_icmp_t icmp;
    cs_udp_t udp;
    cs_tcp_t tcp;

    void (*init)(cs_net_stack_t *self);
    void (*input)(cs_net_stack_t *self, netdev_t *dev, uint8_t *frame,
                  uint64_t len, uint64_t rx_us);
    void (*poll)(cs_net_stack_t *self, netdev_t *dev);
};

extern cs_net_stack_t g_net_stack;

void net_stack_init(void);
void net_stack_input(netdev_t *dev, uint8_t *frame, uint64_t len,
                     uint64_t rx_us);
void net_stack_poll(netdev_t *dev);

/* 兼容旧的分层单例访问形式；实际存储归属于 g_net_stack。 */
#define g_eth (g_net_stack.eth)
#define g_arp (g_net_stack.arp)
#define g_ipv4 (g_net_stack.ipv4)
#define g_icmp (g_net_stack.icmp)
#define g_udp (g_net_stack.udp)
#define g_tcp (g_net_stack.tcp)

#endif
