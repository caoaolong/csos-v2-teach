#ifndef CSOS_NET_TCP_H
#define CSOS_NET_TCP_H

#include <stdint.h>

#include <kernel/net/netdev.h>
#include <netinfo.h>
#include <kernel/spinlock.h>

#define TCP_HDR_LEN 20u
#define TCP_IP_PROTO 6u
#define TCP_PCB_MAX 16
#define TCP_RX_BUF 4096u
#define TCP_MSS 1400u
#define TCP_ACCEPT_MAX 8
#define TCP_EPHEMERAL_MIN 40000u
#define TCP_EPHEMERAL_MAX 60000u
#define TCP_RTO_US 1000000ull
#define TCP_MAX_RETRIES 8

#define TCP_FIN 0x01u
#define TCP_SYN 0x02u
#define TCP_RST 0x04u
#define TCP_PSH 0x08u
#define TCP_ACK 0x10u

#define TCP_SHUT_RD 0
#define TCP_SHUT_WR 1
#define TCP_SHUT_RDWR 2

typedef enum tcp_state
{
    TCP_CLOSED = 0,
    TCP_LISTEN,
    TCP_SYN_SENT,
    TCP_SYN_RCVD,
    TCP_ESTABLISHED,
    TCP_FIN_WAIT_1,
    TCP_FIN_WAIT_2,
    TCP_CLOSE_WAIT,
    TCP_CLOSING,
    TCP_LAST_ACK,
    TCP_TIME_WAIT
} tcp_state_t;

typedef struct tcp_pcb tcp_pcb_t;
typedef struct cs_tcp cs_tcp_t;

struct tcp_pcb
{
    uint8_t used;
    uint8_t state;
    uint8_t orphan;
    uint8_t fin_sent;
    uint8_t fin_acked;
    uint8_t peer_fin;
    uint8_t peer_mac_valid;
    uint8_t retries;
    int err;

    uint16_t local_port;  /* host byte order */
    uint16_t remote_port; /* host byte order */
    uint32_t local_ip_be;
    uint32_t remote_ip_be;
    uint32_t snd_una;
    uint32_t snd_nxt;
    uint32_t snd_wnd;
    uint32_t rcv_nxt;
    uint32_t rcv_wnd;
    uint32_t iss;
    uint32_t irs;
    uint32_t fin_seq;
    uint8_t peer_mac[6];

    uint8_t rx_buf[TCP_RX_BUF];
    uint16_t rx_head;
    uint16_t rx_tail;
    uint16_t rx_count;

    int8_t parent_listener; /* listener slot for unaccepted child, else -1 */
    int8_t accept_q[TCP_ACCEPT_MAX];
    uint8_t accept_head;
    uint8_t accept_tail;
    uint8_t accept_count;

    uint64_t rto_deadline_us;
    uint64_t time_wait_deadline_us;
};

struct cs_tcp
{
    tcp_pcb_t pcbs[TCP_PCB_MAX];
    spinlock_t lock;
    uint16_t ip_id;
    uint16_t ephemeral_next;
    uint32_t iss_next;
};

void cs_tcp_init(cs_tcp_t *self);

tcp_pcb_t *tcp_pcb_alloc(void);
void tcp_pcb_free(tcp_pcb_t *pcb);
int tcp_bind(tcp_pcb_t *pcb, uint16_t port_host);
int tcp_listen(tcp_pcb_t *pcb, int backlog);
int tcp_accept(tcp_pcb_t *listener, tcp_pcb_t **out, int nonblock);
int tcp_connect(tcp_pcb_t *pcb, uint32_t peer_ip_be, uint16_t peer_port_host);
int tcp_send(tcp_pcb_t *pcb, const void *data, uint32_t len);
int tcp_recv(tcp_pcb_t *pcb, void *buf, uint32_t cap, int nonblock);
int tcp_shutdown(tcp_pcb_t *pcb, int how);
void tcp_close(tcp_pcb_t *pcb);
int tcp_peer_info(tcp_pcb_t *pcb, uint32_t *ip_be, uint16_t *port_host);
int tcp_local_info(tcp_pcb_t *pcb, uint32_t *ip_be, uint16_t *port_host);

void tcp_tick(void);
void tcp_on_frame(netdev_t *dev, const uint8_t *frame, uint32_t src_ip_be,
                  uint16_t tcp_offset, uint16_t tcp_len);
int tcp_snapshot(csos_netstat_entry_t *out, unsigned long cap);

#endif
