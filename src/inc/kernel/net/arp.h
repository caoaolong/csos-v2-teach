#ifndef CSOS_NET_ARP_H
#define CSOS_NET_ARP_H

#include <stdint.h>

#include <arp.h>
#include <kernel/net/netcfg.h>

struct netdev;

#define ARP_TABLE_SIZE 8
#define ARP_ENTRY_TTL_MS (60u * 1000u)
#define ARP_RESOLVE_TIMEOUT_MS 3000u
#define ARP_RESOLVE_RETRY_MS 1000u
#define ARP_FRAME_LEN 60

void arp_init();

int arp_lookup(uint32_t ip_be, uint8_t mac_out[6]);

void arp_learn(uint32_t ip_be, const uint8_t mac[6]);
int arp_resolve(struct netdev *dev, uint32_t ip_be, uint8_t mac_out[6]);

void arp_on_frame(struct netdev *dev, const uint8_t *f, uint64_t n);

int arp_table_snapshot(csos_arpent_t *out, unsigned long cap);

#endif
