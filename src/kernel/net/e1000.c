#include <stdint.h>
#include <stddef.h>
#include <kernel/net/e1000.h>
#include <kernel/net/netdev.h>
#include <kernel/pci.h>
#include <kernel/serial.h>
#include <kernel/string.h>
#include <kernel/memory/pmm.h>
#include <kernel/memory/vmm.h>

/* 82540EM 寄存器偏移（BAR0 MMIO，32 位宽） */
#define E1000_CTRL 0x0000u
#define E1000_STATUS 0x0008u
#define E1000_EERD 0x0014u
#define E1000_IMC 0x00D8u
#define E1000_RAL0 0x5400u
#define E1000_RAH0 0x5404u

#define E1000_CTRL_RST (1u << 26)
#define E1000_CTRL_SLU (1u << 6)

/* RX 控制（82540EM） */
#define E1000_RCTL 0x0100u
#define E1000_RCTL_EN (1u << 1)
#define E1000_RCTL_UPE (1u << 3)
#define E1000_RCTL_MPE (1u << 4)
#define E1000_RCTL_RDMTS_HALF (1u << 8)
#define E1000_RCTL_BAM (1u << 15)
#define E1000_RCTL_SECRC (1u << 26)
#define E1000_RDLEN 0x2808u
#define E1000_RDH 0x2810u
#define E1000_RDT 0x2818u
#define E1000_RDBAL 0x2800u
#define E1000_RDBAH 0x2804u

/* TX 控制 */
#define E1000_TCTL 0x0400u
#define E1000_TCTL_EN (1u << 1)
#define E1000_TCTL_PSP (1u << 3)
#define E1000_TIPG 0x0410u
#define E1000_TIPG_COPPER 0x00A0280Au
#define E1000_TDLEN 0x3808u
#define E1000_TDH 0x3810u
#define E1000_TDT 0x3818u
#define E1000_TDBAL 0x3800u
#define E1000_TDBAH 0x3804u

#define E1000_STATUS_LU (1u << 1)
#define E1000_RAH_AV (1u << 31)
#define E1000_MTA 0x5200u
#define E1000_MTA_COUNT 128u

/* 描述符命令/状态 */
#define E1000_TXD_CMD_EOP 0x01u
#define E1000_TXD_CMD_RS 0x08u
#define E1000_RXD_STAT_DD 0x01u
#define E1000_TXD_STAT_DD 0x01u

/* 环大小（阶段 2 固定值；调大前先算 DMA 内存账） */
#define E1000_RX_COUNT 32u
#define E1000_TX_COUNT 32u
#define E1000_BUF_SIZE 2048u
#define E1000_RING_PAGES 1u
#define E1000_BUF_PAGES ((E1000_RX_COUNT * E1000_BUF_SIZE + E1000_TX_COUNT * E1000_BUF_SIZE + PAGE_SIZE - 1) / PAGE_SIZE)

#define E1000_EERD_START (1u << 0)
#define E1000_EERD_DONE (1u << 4)
#define E1000_EERD_ADDR_SHIFT 8
#define E1000_EERD_DATA_SHIFT 16

#define E1000_VENDOR 0x8086u
#define E1000_DEVICE 0x100Eu
#define E1000_BAR0_MIN_SIZE 0x20000u
#define E1000_POLL_LIMIT 100000

static netdev_t g_net0;
static int g_registered;

/* 传统收发描述符（各 16 字节，顺序即寄存器布局） */
typedef struct
{
    uint64_t buf;
    uint16_t len;
    uint16_t csum;
    uint8_t status;
    uint8_t err;
    uint16_t special;
} e1000_rx_desc_t;

typedef struct
{
    uint64_t buf;
    uint16_t len;
    uint8_t cso;
    uint8_t cmd;
    uint8_t status;
    uint8_t css;
    uint16_t special;
} e1000_tx_desc_t;

static inline void e1k_mb()
{
    __asm__ volatile("mfence" ::: "memory");
}

static inline uint32_t e1k_rd(const netdev_t *nd, uint32_t off)
{
    return *(volatile uint32_t *)(nd->mmio + off);
}

static inline void e1k_wr(netdev_t *nd, uint32_t off, uint32_t v)
{
    *(volatile uint32_t *)(nd->mmio + off) = v;
}

static int e1000_probe(const pci_dev_t *d)
{
    if (d == NULL)
        return -1;
    if (d->vendor != E1000_VENDOR || d->device != E1000_DEVICE)
        return -1;
    if (!d->bars[0].present || d->bars[0].is_io || d->bars[0].addr == 0)
        return -1;
    if (d->bars[0].size < E1000_BAR0_MIN_SIZE)
        return -1;
    return 0;
}

static const pci_driver_t g_e1000_driver = {
    "e1000",
    E1000_VENDOR,
    E1000_DEVICE,
    0xFF,
    0xFF,
    e1000_probe,
};

static void e1000_bind_driver()
{
    if (!g_registered)
    {
        if (pci_register_driver(&g_e1000_driver) == 0)
            g_registered = 1;
        else
            log_failure("E1000", "driver register failed\n");
    }
    pci_bind_drivers();
}

static const pci_dev_t *e1000_find()
{
    int i;

    for (i = 0; i < pci_count(); i++)
    {
        const pci_dev_t *d = pci_get(i);

        if (d == NULL)
            continue;
        if (d->bound == &g_e1000_driver)
            return d;
        if (d->vendor == E1000_VENDOR && d->device == E1000_DEVICE &&
            e1000_probe(d) == 0)
            return d;
    }
    return NULL;
}

static int e1000_map_bar0(const pci_dev_t *d)
{
    uint64_t pa;
    uint64_t end;

    pa = d->bars[0].addr & ~(PAGE_SIZE - 1);
    end = (d->bars[0].addr + d->bars[0].size + PAGE_SIZE - 1) &
          ~(PAGE_SIZE - 1);
    for (; pa < end; pa += PAGE_SIZE)
    {
        if (map_page(pa, pa, PTE_PRESENT | PTE_WRITABLE | PTE_WRITE_THROUGH | PTE_CACHE_DISABLE) != 0)
        {
            log_failure("E1000", "BAR0 map failed at 0x%llx\n", pa);
            return -1;
        }
    }
    return 0;
}

static int e1000_eerd(netdev_t *nd, uint8_t word, uint16_t *out)
{
    uint32_t v;
    int i;

    e1k_wr(nd, E1000_EERD, E1000_EERD_START | ((uint32_t)word << E1000_EERD_ADDR_SHIFT));
    for (i = 0; i < E1000_POLL_LIMIT; i++)
    {
        v = e1k_rd(nd, E1000_EERD);
        if (v & E1000_EERD_DONE)
        {
            *out = (uint16_t)(v >> E1000_EERD_DATA_SHIFT);
            return 0;
        }
        __asm__ volatile("pause");
    }
    return -1;
}

/* 安装分配环 */
static int e1000_setup_rings(netdev_t *nd)
{
    uint64_t base;
    uint64_t total_pages;
    e1000_rx_desc_t *rx;
    e1000_tx_desc_t *tx;
    uint8_t *rxb;
    uint8_t *txb;
    uint32_t i;

    total_pages = E1000_RING_PAGES + E1000_BUF_PAGES;
    base = alloc_pages(total_pages);
    if (base == PMM_INVALID_ADDR)
    {
        log_failure("E1000", "ring alloc %llu pages failed\n",
                    (unsigned long long)total_pages);
        return -1;
    }
    rx = (e1000_rx_desc_t *)(uintptr_t)base;
    tx = (e1000_tx_desc_t *)(uintptr_t)(base + 512);
    rxb = (uint8_t *)(uintptr_t)(base + E1000_RING_PAGES * PAGE_SIZE);
    txb = rxb + (uint64_t)E1000_RX_COUNT * E1000_BUF_SIZE;

    for (i = 0; i < E1000_RX_COUNT; i++)
    {
        rx[i].buf = (uint64_t)(rxb + (uint64_t)i * E1000_BUF_SIZE);
        rx[i].len = 0;
        rx[i].csum = 0;
        rx[i].status = 0;
        rx[i].err = 0;
        rx[i].special = 0;
    }
    for (i = 0; i < E1000_TX_COUNT; i++)
    {
        tx[i].buf = (uint64_t)(txb + (uint64_t)i * E1000_BUF_SIZE);
        tx[i].len = 0;
        tx[i].cso = 0;
        tx[i].cmd = 0;
        tx[i].status = 0;
        tx[i].css = 0;
        tx[i].special = 0;
    }

    nd->rx_ring_phys = base;
    nd->rx_ring = rx;
    nd->tx_ring_phys = base + 512;
    nd->tx_ring = tx;
    nd->rx_desc_count = E1000_RX_COUNT;
    nd->tx_desc_count = E1000_TX_COUNT;
    nd->rx_buf_phys = base + E1000_RING_PAGES * PAGE_SIZE;
    nd->rx_buf = rxb;
    nd->tx_buf_phys = nd->rx_buf_phys +
                      (uint64_t)E1000_RX_COUNT * E1000_BUF_SIZE;
    nd->tx_buf = txb;
    nd->buf_stride = E1000_BUF_SIZE;
    nd->rxh = 0;
    nd->rxt = E1000_RX_COUNT - 1;
    nd->txh = 0;
    nd->txt = 0;
    log_success("E1000", "rings: %u+%u desc bufs %uB phys=0x%llx\n",
                E1000_RX_COUNT, E1000_TX_COUNT, E1000_BUF_SIZE, base);
    return 0;
}

/* 调用方已持 nd->lock；只做满盘检查、填槽、敲门铃，不等待完成 */
static int e1000_xmit(netdev_t *nd, const uint8_t *frame, uint64_t len)
{
    e1000_tx_desc_t *tx = (e1000_tx_desc_t *)nd->tx_ring;
    uint32_t count = nd->tx_desc_count;
    uint32_t i = nd->txt;

    if (tx == NULL || count == 0 || nd->tx_buf == NULL || len == 0 ||
        len > nd->buf_stride)
        return -1;
    /* 先回收已完成的，再判满 */
    while (nd->txh != nd->txt &&
           (tx[nd->txh].status & E1000_TXD_STAT_DD))
    {
        tx[nd->txh].status = 0;
        nd->txh = (nd->txh + 1) % count;
    }
    if ((nd->txt + 1) % count == nd->txh)
        return -1;
    kernel_memcpy(nd->tx_buf + (uint64_t)i * nd->buf_stride,
                  (void *)frame, (uint32_t)len);
    tx[i].len = (uint16_t)len;
    tx[i].cso = 0;
    tx[i].cmd = E1000_TXD_CMD_EOP | E1000_TXD_CMD_RS;
    tx[i].status = 0;
    tx[i].css = 0;
    tx[i].special = 0;
    e1k_mb();
    nd->txt = (nd->txt + 1) % count;
    e1k_wr(nd, E1000_TDT, nd->txt);
    e1k_mb();
    return (int)len;
}

/* 拉一帧：1=有帧（olen 置长，描述符已归还），0=空，负值=出错（已丢弃） */
static int e1000_recv_poll(netdev_t *nd, uint8_t *out, uint64_t cap,
                           uint64_t *olen)
{
    e1000_rx_desc_t *rx = (e1000_rx_desc_t *)nd->rx_ring;
    uint32_t count = nd->rx_desc_count;
    uint16_t len;

    if (rx == NULL || count == 0 || nd->rx_buf == NULL || out == NULL ||
        olen == NULL || cap == 0)
        return -1;
    if (!(rx[nd->rxh].status & E1000_RXD_STAT_DD))
        return 0;
    len = rx[nd->rxh].len;
    if (len == 0 || (uint64_t)len > cap || (uint64_t)len > nd->buf_stride)
    {
        rx[nd->rxh].status = 0;
        e1k_mb();
        nd->rxt = nd->rxh;
        e1k_wr(nd, E1000_RDT, nd->rxt);
        e1k_mb();
        nd->rxh = (nd->rxh + 1) % count;
        return -1;
    }
    kernel_memcpy(out, nd->rx_buf + (uint64_t)nd->rxh * nd->buf_stride,
                  len);
    rx[nd->rxh].status = 0;
    e1k_mb();
    nd->rxt = nd->rxh;
    e1k_wr(nd, E1000_RDT, nd->rxt);
    e1k_mb();
    nd->rxh = (nd->rxh + 1) % count;
    *olen = len;
    return 1;
}

static const netdev_ops_t g_e1000_ops = {
    e1000_xmit,
    e1000_recv_poll,
};

/* 写 MAC 回 RAR（复位会清零），清组播表，配收发控制并拉链路 */
static int e1000_link_up(netdev_t *nd)
{
    uint32_t ral;
    uint32_t rah;
    uint32_t rctl;
    uint32_t tctl;
    uint32_t status;
    uint32_t i;

    ral = (uint32_t)nd->mac[0] | ((uint32_t)nd->mac[1] << 8) |
          ((uint32_t)nd->mac[2] << 16) | ((uint32_t)nd->mac[3] << 24);
    rah = E1000_RAH_AV | (uint32_t)nd->mac[4] |
          ((uint32_t)nd->mac[5] << 8);
    e1k_wr(nd, E1000_RAL0, ral);
    e1k_wr(nd, E1000_RAH0, rah);
    e1k_mb();
    if (e1k_rd(nd, E1000_RAL0) != ral || e1k_rd(nd, E1000_RAH0) != rah)
    {
        log_failure("E1000", "RAR0 readback mismatch\n");
        return -1;
    }

    for (i = 0; i < E1000_MTA_COUNT; i++)
        e1k_wr(nd, E1000_MTA + i * 4, 0);
    e1k_mb();

    e1k_wr(nd, E1000_RDBAL, (uint32_t)(nd->rx_ring_phys & 0xFFFFFFFFu));
    e1k_wr(nd, E1000_RDBAH, (uint32_t)(nd->rx_ring_phys >> 32));
    e1k_wr(nd, E1000_RDLEN,
           (uint32_t)(nd->rx_desc_count * sizeof(e1000_rx_desc_t)));
    e1k_wr(nd, E1000_TDBAL, (uint32_t)(nd->tx_ring_phys & 0xFFFFFFFFu));
    e1k_wr(nd, E1000_TDBAH, (uint32_t)(nd->tx_ring_phys >> 32));
    e1k_wr(nd, E1000_TDLEN,
           (uint32_t)(nd->tx_desc_count * sizeof(e1000_tx_desc_t)));
    e1k_mb();
    e1k_wr(nd, E1000_RDH, 0);
    e1k_wr(nd, E1000_TDH, 0);
    e1k_wr(nd, E1000_RDT, nd->rx_desc_count - 1);
    e1k_wr(nd, E1000_TDT, 0);
    e1k_mb();

    rctl = E1000_RCTL_EN | E1000_RCTL_UPE | E1000_RCTL_MPE |
           E1000_RCTL_RDMTS_HALF | E1000_RCTL_BAM | E1000_RCTL_SECRC;
    e1k_wr(nd, E1000_RCTL, rctl);
    e1k_mb();
    e1k_wr(nd, E1000_TIPG, E1000_TIPG_COPPER);
    e1k_mb();
    tctl = E1000_TCTL_EN | E1000_TCTL_PSP;
    e1k_wr(nd, E1000_TCTL, tctl);
    e1k_mb();

    e1k_wr(nd, E1000_CTRL, e1k_rd(nd, E1000_CTRL) | E1000_CTRL_SLU);
    e1k_mb();
    for (i = 0; i < E1000_POLL_LIMIT; i++)
    {
        if (e1k_rd(nd, E1000_STATUS) & E1000_STATUS_LU)
            break;
        __asm__ volatile("pause");
    }
    status = e1k_rd(nd, E1000_STATUS);
    rctl = e1k_rd(nd, E1000_RCTL);
    tctl = e1k_rd(nd, E1000_TCTL);
    log_success("E1000",
                "link %s status=0x%x rctl=0x%x tctl=0x%x rdh=%u rdt=%u tdh=%u tdt=%u\n",
                (status & E1000_STATUS_LU) ? "UP" : "DOWN", status,
                rctl, tctl, e1k_rd(nd, E1000_RDH),
                e1k_rd(nd, E1000_RDT), e1k_rd(nd, E1000_TDH),
                e1k_rd(nd, E1000_TDT));
    if (!(status & E1000_STATUS_LU))
        return -1;
    return 0;
}

int init_e1000()
{
    const pci_dev_t *pd;
    netdev_t *nd = &g_net0;
    uint16_t cmd;
    uint32_t ctrl_before;
    uint32_t ctrl;
    uint32_t status;
    uint32_t ral;
    uint32_t rah;
    uint16_t ew[3] = {0, 0, 0};
    int eer_ok = 1;
    int i;

    e1000_bind_driver();
    pd = e1000_find();
    if (pd == NULL)
    {
        log_failure("E1000", "no 8086:100e device found\n");
        return -1;
    }

    kernel_memset(nd, 0, (uint32_t)sizeof(*nd));
    kernel_strncpy(nd->name, "net0", NETDEV_NAME_MAX);
    spin_lock_init(&nd->lock);
    nd->state = NETDEV_UNINIT;
    nd->ops = &g_e1000_ops;
    nd->pci_dev = pd;
    nd->mmio_phys = pd->bars[0].addr;
    nd->mmio_size = pd->bars[0].size;

    cmd = pci_enable(pd, PCI_CMD_MEM_SPACE | PCI_CMD_BUS_MASTER);
    if ((cmd & (PCI_CMD_MEM_SPACE | PCI_CMD_BUS_MASTER)) !=
        (PCI_CMD_MEM_SPACE | PCI_CMD_BUS_MASTER))
    {
        log_failure("E1000", "pci_enable failed, cmd=0x%x\n", cmd);
        return -1;
    }

    if (e1000_map_bar0(pd) != 0)
        return -1;
    nd->mmio = (volatile uint8_t *)(uintptr_t)pd->bars[0].addr;

    ctrl_before = e1k_rd(nd, E1000_CTRL);

    e1k_wr(nd, E1000_IMC, 0xFFFFFFFFu);
    e1k_mb();
    e1k_wr(nd, E1000_CTRL, ctrl_before | E1000_CTRL_RST);
    e1k_mb();

    for (i = 0; i < E1000_POLL_LIMIT; i++)
    {
        if (!(e1k_rd(nd, E1000_CTRL) & E1000_CTRL_RST))
            break;
        __asm__ volatile("pause");
    }
    if (i == E1000_POLL_LIMIT)
    {
        log_failure("E1000", "reset timed out, ctrl=0x%x\n",
                    e1k_rd(nd, E1000_CTRL));
        return -1;
    }
    e1k_wr(nd, E1000_IMC, 0xFFFFFFFFu);
    e1k_mb();

    ctrl = e1k_rd(nd, E1000_CTRL);
    status = e1k_rd(nd, E1000_STATUS);
    ral = e1k_rd(nd, E1000_RAL0);
    rah = e1k_rd(nd, E1000_RAH0);

    nd->mac[0] = (uint8_t)(ral & 0xFFu);
    nd->mac[1] = (uint8_t)((ral >> 8) & 0xFFu);
    nd->mac[2] = (uint8_t)((ral >> 16) & 0xFFu);
    nd->mac[3] = (uint8_t)((ral >> 24) & 0xFFu);
    nd->mac[4] = (uint8_t)(rah & 0xFFu);
    nd->mac[5] = (uint8_t)((rah >> 8) & 0xFFu);

    for (i = 0; i < 3; i++)
    {
        if (e1000_eerd(nd, (uint8_t)i, &ew[i]) != 0)
        {
            eer_ok = 0;
            break;
        }
    }

    log_success("E1000",
                "%02x:%02x.%x irq=%u BAR0=0x%llx+0x%llx cmd=0x%x ctrl=0x%x status=0x%x\n",
                pd->bus, pd->slot, pd->func, pd->irq,
                (uint64_t)pd->bars[0].addr, (uint64_t)pd->bars[0].size,
                (unsigned int)cmd, ctrl, status);
    log_success("E1000",
                "mac=%02x:%02x:%02x:%02x:%02x:%02x ral=0x%x rah=0x%x\n",
                (unsigned int)nd->mac[0], (unsigned int)nd->mac[1],
                (unsigned int)nd->mac[2], (unsigned int)nd->mac[3],
                (unsigned int)nd->mac[4], (unsigned int)nd->mac[5],
                ral, rah);
    if (eer_ok)
        log_success("E1000", "eeprom=%04x %04x %04x ctrl_before=0x%x\n",
                    (unsigned int)ew[0], (unsigned int)ew[1],
                    (unsigned int)ew[2], ctrl_before);
    else
        log_failure("E1000", "EEPROM read timed out (RAL/RAH still valid)\n");

    nd->state = NETDEV_READY;
    if (netdev_register(nd) != 0)
        return -1;

    /* 描述符环 */
    if (e1000_setup_rings(nd) != 0)
        return -1;
    if (e1000_link_up(nd) != 0)
    {
        log_failure("E1000", "link down, staying READY\n");
        return -1;
    }
    nd->state = NETDEV_UP;
    log_success("E1000", "net0 UP\n");
    return 0;
}

const uint8_t *e1000_mac()
{
    netdev_t *nd = netdev_get(0);

    return (nd != NULL && nd->state != NETDEV_UNINIT) ? nd->mac : NULL;
}
