#ifndef CSOS_NET_UDP_H
#define CSOS_NET_UDP_H

#include <stdint.h>

#include <kernel/net/netdev.h>

#define UDP_HDR_LEN 8u
#define UDP_IP_PROTO 17u
#define UDP_PCB_MAX 8
#define UDP_RX_SLOTS 4
#define UDP_MAX_PAYLOAD 1400u
#define UDP_EPHEMERAL_MIN 40000u
#define UDP_EPHEMERAL_MAX 60000u

typedef struct udp_pcb udp_pcb_t;

struct udp_pcb
{
    uint16_t local_port; /* 主机字节序；0 表示尚未绑定 */
    uint8_t used;
    uint8_t head;
    uint8_t tail;
    uint8_t count;

    struct
    {
        uint32_t src_ip_be;
        uint16_t src_port; /* 主机字节序 */
        uint16_t len;
        uint8_t data[UDP_MAX_PAYLOAD];
    } rx[UDP_RX_SLOTS];

    /* 实例方法：首参固定为 PCB 自身，不额外定义函数指针类型别名。 */
    int (*bind)(udp_pcb_t *self, uint16_t port_host);
    int (*sendto)(udp_pcb_t *self, uint32_t dst_ip_be, uint16_t dst_port_host,
                  const void *data, uint32_t len);
    int (*recvfrom)(udp_pcb_t *self, void *buf, uint32_t cap,
                    uint32_t *src_ip_be, uint16_t *src_port_host);
    void (*close)(udp_pcb_t *self);
};

void udp_init(void);

udp_pcb_t *udp_pcb_alloc(void);
void udp_pcb_free(udp_pcb_t *pcb);

int udp_bind(udp_pcb_t *pcb, uint16_t port_host);
int udp_sendto(udp_pcb_t *pcb, uint32_t dst_ip_be, uint16_t dst_port_host,
               const void *data, uint32_t len);
int udp_recvfrom(udp_pcb_t *pcb, void *buf, uint32_t cap,
                 uint32_t *src_ip_be, uint16_t *src_port_host);

void udp_on_frame(netdev_t *dev, const uint8_t *frame, uint32_t src_ip_be,
                  uint16_t udp_offset, uint16_t udp_len);

#endif
