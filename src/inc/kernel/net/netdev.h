#ifndef CSOS_NETDEV_H
#define CSOS_NETDEV_H

#include <stdint.h>
#include <stddef.h>
#include <netinfo.h>
#include <kernel/spinlock.h>

#define NETDEV_NAME_MAX 16
#define NETDEV_MAC_LEN 6
#define NETDEV_MAX 4

typedef enum
{
    NETDEV_UNINIT = 0, /* 已分配，尚未探测 */
    NETDEV_READY = 1,  /* 探测/复位完成，MAC 可用（阶段 1） */
    NETDEV_UP = 2,     /* 描述符环就绪，可收发（阶段 2） */
} netdev_state_t;

typedef struct netdev netdev_t;

typedef struct netdev_ops
{
    int (*xmit)(netdev_t *dev, const uint8_t *frame, uint64_t len);
    int (*recv_poll)(netdev_t *dev, uint8_t *out, uint64_t cap,
                     uint64_t *olen);
} netdev_ops_t;

typedef struct netdev
{
    char name[NETDEV_NAME_MAX];
    netdev_state_t state;

    /* PCI 与 MMIO */
    const void *pci_dev; /* const pci_dev_t *，避免头文件互相依赖 */
    volatile uint8_t *mmio;
    uint64_t mmio_phys;
    uint64_t mmio_size;

    uint8_t mac[NETDEV_MAC_LEN];

    /* RX/TX 描述符环：阶段 2 分配并填充 */
    uint64_t rx_ring_phys;
    void *rx_ring;
    uint64_t tx_ring_phys;
    void *tx_ring;
    uint32_t rx_desc_count;
    uint32_t tx_desc_count;
    uint32_t rxh, rxt, txh, txt;

    /* 帧缓冲池：阶段 2 分配 */
    uint64_t rx_buf_phys;
    uint8_t *rx_buf;
    uint64_t tx_buf_phys;
    uint8_t *tx_buf;
    uint32_t buf_stride;

    spinlock_t lock;

    /* 驱动后端（阶段 2 由驱动在注册前填好；为空则收发不可用） */
    const netdev_ops_t *ops;

    /* 统计 */
    uint64_t tx_packets;
    uint64_t rx_packets;
    uint64_t tx_dropped;
    uint64_t rx_dropped;

    struct netdev *next;
} netdev_t;

void init_net_dev();

void netdev_registry_init(void);
int netdev_register(netdev_t *dev);
netdev_t *netdev_get(int idx);
netdev_t *netdev_find(const char *name);
uint32_t netdev_count(void);

/*
 * 内核内部收发接口（阶段 A 定签名，阶段 2/C/D 填充实现）。
 * net_send_frame : 拷贝进 TX 槽并敲门铃，返回帧长；满/未就绪返回负值。
 * net_poll_rx   : 把 RX 环上 DD 置位的帧搬进内核队列，返回搬移帧数。
 * net_recv_frame: 从队列取一帧写入 buf；返回完整帧长（cap 不足则截断拷贝，
 *                 返回值仍是原长，调用方据此察觉截断）；空返回负值。
 */
int net_send_frame(netdev_t *dev, const void *buf, uint64_t len);
int net_poll_rx(netdev_t *dev);
int64_t net_recv_frame(netdev_t *dev, void *buf, uint64_t cap);
int netdev_info_snapshot(csos_netdev_info_t *out, unsigned long cap);

#endif
