#ifndef CSOS_NET_UDP_H
#define CSOS_NET_UDP_H

#include <stdint.h>

#include <kernel/net/netdev.h>
#include <netinfo.h>
#include <kernel/spinlock.h>

#define UDP_HDR_LEN 8u
#define UDP_IP_PROTO 17u
#define UDP_PCB_MAX 8
#define UDP_RX_SLOTS 8
#define UDP_MAX_PAYLOAD 1400u
#define UDP_EPHEMERAL_MIN 40000u
#define UDP_EPHEMERAL_MAX 60000u

typedef struct udp_pcb udp_pcb_t;
typedef struct cs_udp cs_udp_t;

struct udp_pcb
{
    uint16_t local_port; /* 主机字节序；0 表示尚未绑定 */
    uint32_t peer_ip_be;
    uint16_t peer_port; /* 主机字节序 */
    uint8_t connected;
    uint8_t used;
    uint8_t head;
    uint8_t tail;
    uint8_t count;

    cs_udp_t *owner;

    struct
    {
        uint32_t src_ip_be;
        uint16_t src_port; /* 主机字节序 */
        uint16_t len;
        uint8_t data[UDP_MAX_PAYLOAD];
    } rx[UDP_RX_SLOTS];

    int (*bind)(udp_pcb_t *self, uint16_t port_host);
    int (*connect)(udp_pcb_t *self, uint32_t peer_ip_be,
                   uint16_t peer_port_host);
    int (*send)(udp_pcb_t *self, const void *data, uint32_t len);
    int (*sendto)(udp_pcb_t *self, uint32_t dst_ip_be, uint16_t dst_port_host,
                  const void *data, uint32_t len);
    int (*recv)(udp_pcb_t *self, void *buf, uint32_t cap);
    int (*recvfrom)(udp_pcb_t *self, void *buf, uint32_t cap,
                    uint32_t *src_ip_be, uint16_t *src_port_host);
    void (*close)(udp_pcb_t *self);
};

/* UDP 协议管理器：PCB 表、接收锁、临时端口和 IP ID。 */
struct cs_udp
{
    udp_pcb_t pcbs[UDP_PCB_MAX];
    spinlock_t lock;
    uint16_t ip_id;
    uint16_t ephemeral_next;

    void (*init)(cs_udp_t *self);
    udp_pcb_t *(*alloc_pcb)(cs_udp_t *self);
    void (*input)(cs_udp_t *self, netdev_t *dev, const uint8_t *frame,
                  uint32_t src_ip_be, uint32_t dst_ip_be,
                  uint16_t udp_offset, uint16_t udp_len);
};

void cs_udp_init(cs_udp_t *self);

void udp_init(void);

udp_pcb_t *udp_pcb_alloc(void);
void udp_pcb_free(udp_pcb_t *pcb);

int udp_bind(udp_pcb_t *pcb, uint16_t port_host);
int udp_sendto(udp_pcb_t *pcb, uint32_t dst_ip_be, uint16_t dst_port_host,
               const void *data, uint32_t len);
int udp_recvfrom(udp_pcb_t *pcb, void *buf, uint32_t cap,
                 uint32_t *src_ip_be, uint16_t *src_port_host);

void udp_on_frame(netdev_t *dev, const uint8_t *frame, uint32_t src_ip_be,
                  uint32_t dst_ip_be, uint16_t udp_offset, uint16_t udp_len);
int udp_snapshot(csos_netstat_entry_t *out, unsigned long cap);

#endif
