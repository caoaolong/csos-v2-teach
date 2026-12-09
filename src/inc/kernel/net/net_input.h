#ifndef CSOS_NET_NET_INPUT_H
#define CSOS_NET_NET_INPUT_H

#include <stdint.h>

#include <kernel/net/netdev.h>

#define NET_INPUT_BUDGET 32u

void net_input_on_frame(netdev_t *dev, uint8_t *f, uint64_t n,
                        uint64_t rx_us);

void net_input_tick(netdev_t *dev);

#endif
