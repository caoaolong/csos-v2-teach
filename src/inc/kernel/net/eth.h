#ifndef CSOS_NET_ETH_H
#define CSOS_NET_ETH_H

#include <stdint.h>

#include <kernel/net/netdev.h>

#define ETH_HDR_LEN 14u
#define ETH_MIN_FRAME_LEN 60u
#define ETH_TYPE_IPV4 0x0800u
#define ETH_TYPE_ARP 0x0806u

typedef struct cs_eth cs_eth_t;

/* Ethernet 层当前只负责帧类型读取和上层 demux；帧填充仍由各协议发送路径完成。 */
struct cs_eth
{
    uint16_t (*type)(cs_eth_t *self, const uint8_t *frame);
    void (*input)(cs_eth_t *self, netdev_t *dev, uint8_t *frame, uint64_t len,
                  uint64_t rx_us);
};

void cs_eth_init(cs_eth_t *self);

uint16_t eth_type(const uint8_t *frame);
void eth_on_frame(netdev_t *dev, uint8_t *frame, uint64_t len,
                  uint64_t rx_us);

#endif
