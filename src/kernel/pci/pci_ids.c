#include <kernel/pci.h>
#include <stdint.h>
#include <stddef.h>

/* PCI ID 名字库：静态小表 */

typedef struct
{
    uint16_t vendor;
    const char *name;
} pci_vendor_name_t;

static const pci_vendor_name_t g_vendors[] = {
    {0x8086, "Intel"},
    {0x1022, "AMD"},
    {0x1002, "AMD/ATI"},
    {0x10DE, "NVIDIA"},
    {0x10EC, "Realtek"},
    {0x1013, "Cirrus Logic"},
    {0x1039, "SiS"},
    {0x1106, "VIA"},
    {0x1234, "Bochs/QEMU"},
    {0x15AD, "VMware"},
    {0x1AF4, "Red Hat Virtio"},
    {0x1B36, "Red Hat QEMU"},
};

typedef struct
{
    uint16_t vendor;
    uint16_t device;
    const char *name;
} pci_device_name_t;

static const pci_device_name_t g_devices[] = {
    /* Intel：QEMU i440FX/PIIX3 平台 + 常见网卡/存储 */
    {0x8086, 0x1237, "440FX Host bridge"},
    {0x8086, 0x7000, "PIIX3 ISA bridge"},
    {0x8086, 0x7010, "PIIX3 IDE"},
    {0x8086, 0x7110, "PIIX4 ISA bridge"},
    {0x8086, 0x7113, "PIIX3 ACPI bridge"},
    {0x8086, 0x7020, "PIIX3 USB UHCI"},
    {0x8086, 0x100E, "82540EM Gigabit Ethernet (e1000)"},
    {0x8086, 0x100F, "82545EM Gigabit Ethernet (e1000)"},
    {0x8086, 0x10D3, "82574L Gigabit Ethernet (e1000e)"},
    {0x8086, 0x2415, "AC97 Audio"},
    {0x8086, 0x27D8, "HD Audio"},
    {0x8086, 0x2922, "ICH9 AHCI"},
    {0x8086, 0x2930, "ICH9 SMBus"},
    /* Bochs/QEMU 显示 */
    {0x1234, 0x1111, "Bochs VGA"},
    /* Cirrus：QEMU -vga cirrus */
    {0x1013, 0x00B8, "GD 5446 VGA (Cirrus)"},
    /* Realtek 网卡 */
    {0x10EC, 0x8029, "RTL8029 (NE2000 clone)"},
    {0x10EC, 0x8139, "RTL8139 Fast Ethernet"},
    {0x10EC, 0x8168, "RTL8168 Gigabit Ethernet"},
    /* AMD PCnet（QEMU -net nic,model=pcnet） */
    {0x1022, 0x2000, "PCnet LANCE Ethernet"},
    /* VMware 显示 */
    {0x15AD, 0x0405, "SVGA II"},
    /* Virtio 过渡 ID（legacy）：1000 起按功能号递增 */
    {0x1AF4, 0x1000, "Virtio network"},
    {0x1AF4, 0x1001, "Virtio block"},
    {0x1AF4, 0x1002, "Virtio balloon"},
    {0x1AF4, 0x1003, "Virtio console"},
    {0x1AF4, 0x1004, "Virtio SCSI"},
    {0x1AF4, 0x1005, "Virtio RNG"},
    {0x1AF4, 0x1009, "Virtio 9P"},
    /* Virtio 过渡 ID：GPU 功能号 16 */
    {0x1AF4, 0x1010, "Virtio GPU (legacy)"},
    /* Virtio 现代 ID（1040 基址 + 功能号） */
    {0x1AF4, 0x1041, "Virtio network (modern)"},
    {0x1AF4, 0x1042, "Virtio block (modern)"},
    {0x1AF4, 0x1043, "Virtio console (modern)"},
    {0x1AF4, 0x1050, "Virtio GPU"},
};

typedef struct
{
    uint8_t class_code; /* 0xFF=通配本类全部子类 */
    uint8_t subclass;   /* 0xFF=通配 */
    const char *name;
} pci_class_name_t;

static const pci_class_name_t g_classes[] = {
    /* 大众存储 */
    {0x01, 0x00, "SCSI controller"},
    {0x01, 0x01, "IDE controller"},
    {0x01, 0x06, "SATA controller (AHCI)"},
    {0x01, 0x08, "NVMe controller"},
    {0x01, 0xFF, "Mass storage controller"},
    /* 网络 */
    {0x02, 0x00, "Ethernet controller"},
    {0x02, 0xFF, "Network controller"},
    /* 显示 */
    {0x03, 0x00, "VGA compatible controller"},
    {0x03, 0x01, "3D controller"},
    {0x03, 0x80, "Display controller (other)"},
    {0x03, 0xFF, "Display controller"},
    /* 多媒体 */
    {0x04, 0x01, "Multimedia audio controller"},
    {0x04, 0xFF, "Multimedia controller"},
    /* 内存 */
    {0x05, 0x00, "RAM controller"},
    {0x05, 0xFF, "Memory controller"},
    /* 桥 */
    {0x06, 0x00, "Host bridge"},
    {0x06, 0x01, "ISA bridge"},
    {0x06, 0x04, "PCI bridge"},
    {0x06, 0x80, "ACPI bridge"},
    {0x06, 0xFF, "Bridge"},
    /* 通信 */
    {0x07, 0x00, "Serial controller"},
    {0x07, 0xFF, "Communication controller"},
    /* 系统外设 */
    {0x08, 0x00, "PIC"},
    {0x08, 0x01, "DMA controller"},
    {0x08, 0x02, "Timer"},
    {0x08, 0x03, "RTC"},
    {0x08, 0xFF, "System peripheral"},
    /* 输入 */
    {0x09, 0xFF, "Input device controller"},
    /* 处理器 */
    {0x0B, 0xFF, "Processor"},
    /* 串行总线 */
    {0x0C, 0x00, "FireWire controller"},
    {0x0C, 0x03, "USB controller"},
    {0x0C, 0x05, "SMBus controller"},
    {0x0C, 0xFF, "Serial bus controller"},
    /* 无线 */
    {0x0D, 0xFF, "Wireless controller"},
    /* 智能控制器 */
    {0x0E, 0xFF, "Intelligent controller"},
    /* 加密 */
    {0x10, 0xFF, "Encryption controller"},
    /* 信号处理 */
    {0x11, 0xFF, "Signal processing controller"},
};

const char *pci_vendor_name(uint16_t vendor)
{
    unsigned long i;

    for (i = 0; i < sizeof(g_vendors) / sizeof(g_vendors[0]); i++)
    {
        if (g_vendors[i].vendor == vendor)
            return g_vendors[i].name;
    }
    return "Unknown vendor";
}

const char *pci_device_name(uint16_t vendor, uint16_t device)
{
    unsigned long i;

    for (i = 0; i < sizeof(g_devices) / sizeof(g_devices[0]); i++)
    {
        if (g_devices[i].vendor == vendor && g_devices[i].device == device)
            return g_devices[i].name;
    }
    return NULL; /* 未命中：调用方回退为厂商名 */
}

const char *pci_class_name(uint8_t class_code, uint8_t subclass)
{
    unsigned long i;

    for (i = 0; i < sizeof(g_classes) / sizeof(g_classes[0]); i++)
    {
        if (g_classes[i].class_code != class_code)
            continue;
        if (g_classes[i].subclass != 0xFF && g_classes[i].subclass != subclass)
            continue;
        return g_classes[i].name;
    }
    return "Unknown class";
}
