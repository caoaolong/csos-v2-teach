#ifndef CSOS_PCI_H
#define CSOS_PCI_H

#include <stdint.h>

#define PCI_MAX_DEVICES 32
#define PCI_MAX_DRIVERS 16

#define PCI_CMD_IO_SPACE (1u << 0)
#define PCI_CMD_MEM_SPACE (1u << 1)
#define PCI_CMD_BUS_MASTER (1u << 2)

struct pci_dev;
struct pci_driver;
typedef struct pci_driver
{
    const char *name;
    uint16_t vendor;
    uint16_t device;
    uint8_t class_code;
    uint8_t subclass;
    int (*probe)(const struct pci_dev *d);
} pci_driver_t;

typedef struct pci_bar
{
    uint64_t addr; /* I/O 端口基址或 MMIO 物理基址 */
    uint64_t size; /* 窗口大小（尺寸探测得出） */
    int is_io;     /* 1=I/O 端口，0=MMIO */
    int is64;      /* 1=64 位 MMIO（占两条 BAR 槽） */
    int present;   /* 1=该槽有效 */
} pci_bar_t;

typedef struct pci_dev
{
    uint8_t bus;
    uint8_t slot;
    uint8_t func;
    uint16_t vendor;
    uint16_t device;
    uint8_t class_code;
    uint8_t subclass;
    uint8_t prog_if;
    uint8_t header;                 /* 低 7 位：0=普通设备，1=PCI 桥 */
    uint8_t irq;                    /* 中断线（传统 INTx，由固件/ACPI 填） */
    uint8_t int_pin;                /* 中断引脚（0x3D：0=不用，1-4=INTA-D），阶段 2 路由用 */
    uint8_t cmd;                    /* 命令寄存器低 8 位回读（使能确认用） */
    const struct pci_driver *bound; /* 已认领的驱动，无则 NULL */
    pci_bar_t bars[6];
} pci_dev_t;

/* 配置空间读写（offset 须按位宽对齐要求传，函数内取整） */
uint32_t pci_cfg_read32(uint8_t bus, uint8_t slot, uint8_t func, uint8_t off);
void pci_cfg_write32(uint8_t bus, uint8_t slot, uint8_t func, uint8_t off,
                     uint32_t v);
uint16_t pci_cfg_read16(uint8_t bus, uint8_t slot, uint8_t func, uint8_t off);
uint8_t pci_cfg_read8(uint8_t bus, uint8_t slot, uint8_t func, uint8_t off);

/* 枚举结果查询 */
int pci_count(void);
const pci_dev_t *pci_get(int idx);

/* 驱动注册（静态描述，内核持有指针；满返回 -1）与绑定 */
int pci_register_driver(const pci_driver_t *drv);
void pci_bind_drivers(void);

/* 使能：置位命令寄存器指定位并读回确认，返回读回值 */
uint16_t pci_enable(const pci_dev_t *d, uint16_t flags);

const char *pci_vendor_name(uint16_t vendor);
const char *pci_device_name(uint16_t vendor, uint16_t device);
const char *pci_class_name(uint8_t class_code, uint8_t subclass);

/* 打印设备清单（含每个设备已绑定的驱动名），可在全部驱动登记后单独调用 */
void pci_dump_devices();

/* 扫描全部总线并使能设备；不绑定驱动、不打印清单 */
void init_pci();

#endif
