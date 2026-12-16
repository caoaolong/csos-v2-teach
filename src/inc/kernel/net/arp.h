#ifndef CSOS_NET_ARP_H
#define CSOS_NET_ARP_H

#include <stdint.h>

#include <arp.h>
#include <kernel/net/netcfg.h>
#include <kernel/spinlock.h>

struct netdev;

#define ARP_TABLE_SIZE 8
#define ARP_ENTRY_TTL_MS (60u * 1000u)
#define ARP_RESOLVE_TIMEOUT_MS 3000u
#define ARP_RESOLVE_RETRY_MS 1000u
#define ARP_FRAME_LEN 60

typedef struct cs_arp_entry
{
    uint32_t ip_be;
    uint8_t mac[6];
    uint8_t valid;
    uint64_t expiry_ms;
} cs_arp_entry_t;

typedef struct cs_arp cs_arp_t;

/* ARP 单例：地址学习表、淘汰游标和解析入口都收敛到同一对象。 */
struct cs_arp
{
    cs_arp_entry_t entries[ARP_TABLE_SIZE];
    uint32_t victim;
    spinlock_t lock;

    void (*init)(cs_arp_t *self);
    int (*lookup)(cs_arp_t *self, uint32_t ip_be, uint8_t mac_out[6]);
    void (*learn)(cs_arp_t *self, uint32_t ip_be, const uint8_t mac[6]);
    int (*resolve)(cs_arp_t *self, struct netdev *dev, uint32_t ip_be,
                   uint8_t mac_out[6]);
    void (*input)(cs_arp_t *self, struct netdev *dev, const uint8_t *frame,
                  uint64_t len);
    int (*table_snapshot)(cs_arp_t *self, csos_arpent_t *out,
                          unsigned long cap);
};

void cs_arp_init(cs_arp_t *self);

/* 兼容入口。 */
void arp_init(void);

int arp_lookup(uint32_t ip_be, uint8_t mac_out[6]);

void arp_learn(uint32_t ip_be, const uint8_t mac[6]);

int arp_resolve(struct netdev *dev, uint32_t ip_be, uint8_t mac_out[6]);

void arp_on_frame(struct netdev *dev, const uint8_t *f, uint64_t n);

int arp_table_snapshot(csos_arpent_t *out, unsigned long cap);

#endif
