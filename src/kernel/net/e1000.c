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
    return 0;
}

const uint8_t *e1000_mac()
{
    netdev_t *nd = netdev_get(0);

    return (nd != NULL && nd->state != NETDEV_UNINIT) ? nd->mac : NULL;
}
