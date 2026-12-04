/* AHCI（SATA）磁盘后端：实现 ata_ops_t，与 ATA PIO 后端共存可切换（csos.cfg 的 disk= 选择）。
 *
 * 设计要点（教学版，够用优先）：
 * - 经 PCI 类码 01/06 定位 AHCI 控制器，BAR5(ABAR) 恒等映射后按 HBA/Port 寄存器编程；
 * - 同步轮询完成（不接中断），与上层同步的块设备接口（vdev read/write_blocks）天然契合；
 * - 所有 DMA 目标走一块固定 128KiB 连续物理内存（bounce），读写分块搬运，
 *   避免调用方缓冲区物理不连续的问题；吞吐仍远高于 PIO 逐字搬运；
 * - 盘号 = AHCI 端口号（0 起），QEMU 下 port0=DMBR、port1=DGPT，对应 hd0/hd1。
 */
#include <kernel/ata/ata.h>
#include <kernel/kernel.h>
#include <kernel/serial.h>
#include <kernel/spinlock.h>
#include <kernel/cpu.h>
#include <kernel/string.h>
#include <kernel/pci.h>
#include <kernel/memory/pmm.h>
#include <kernel/memory/vmm.h>

/* ---- HBA 全局寄存器（偏移见 AHCI 1.3.1 §3） ---- */
typedef struct ahci_hba
{
    volatile uint32_t cap;     /* 0x00 主机能力 */
    volatile uint32_t ghc;     /* 0x04 全局控制：bit31 AE 使能 AHCI */
    volatile uint32_t is;      /* 0x08 中断状态 */
    volatile uint32_t pi;      /* 0x0C 已实现端口位图 */
    volatile uint32_t vs;      /* 0x10 版本 */
    volatile uint32_t ccc_ctl; /* 0x14 */
    volatile uint32_t ccc_pts; /* 0x18 */
    volatile uint32_t em_loc;  /* 0x1C */
    volatile uint32_t em_ctl;  /* 0x20 */
    volatile uint32_t cap2;    /* 0x24 扩展能力：bit0 支持 BIOS/OS 交接 */
    volatile uint32_t bohc;    /* 0x28 BIOS/OS 交接控制 */
} ahci_hba_t;

/* ---- 端口寄存器组（每端口 0x80 字节，自 0x100 起） ---- */
typedef struct ahci_port
{
    volatile uint32_t clb;  /* 0x00 命令列表基址低 */
    volatile uint32_t clbu; /* 0x04 命令列表基址高 */
    volatile uint32_t fb;   /* 0x08 FIS 接收区基址低 */
    volatile uint32_t fbu;  /* 0x0C FIS 接收区基址高 */
    volatile uint32_t is;   /* 0x10 中断状态 */
    volatile uint32_t ie;   /* 0x14 中断使能 */
    volatile uint32_t cmd;  /* 0x18 命令与状态 */
    volatile uint32_t rsv0; /* 0x1C */
    volatile uint32_t tfd;  /* 0x20 任务文件数据（ATA 状态/错误影子） */
    volatile uint32_t sig;  /* 0x24 设备签名 */
    volatile uint32_t ssts; /* 0x28 SATA 状态：DET/IPM */
    volatile uint32_t sctl; /* 0x2C SATA 控制 */
    volatile uint32_t serr; /* 0x30 SATA 错误（写 1 清） */
    volatile uint32_t sact; /* 0x34 SATA 主动 */
    volatile uint32_t ci;   /* 0x38 命令下发位图 */
    volatile uint32_t sntf; /* 0x3C */
    volatile uint32_t fbs;  /* 0x40 */
    volatile uint32_t rsv1[11];
    volatile uint32_t vendor[4];
} ahci_port_t;

/* 命令头（命令列表每项 32 字节） */
typedef struct ahci_cmd_header
{
    uint16_t flags; /* CFL[4:0]、W(bit6) 等 */
    uint16_t prdtl; /* PRDT 条目数 */
    volatile uint32_t prdbc; /* 硬件回写的已传字节数 */
    uint32_t ctba;  /* 命令表基址低 */
    uint32_t ctbau; /* 命令表基址高 */
    uint32_t rsv[4];
} ahci_cmd_header_t;

/* 物理区域描述表条目：一段 DMA 数据区 */
typedef struct ahci_prd
{
    uint32_t dba;
    uint32_t dbau;
    uint32_t rsv;
    uint32_t dbc; /* 字节数-1（bit31 为中断标志，本驱动轮询不用） */
} ahci_prd_t;

/* 命令表：CFIS + ACMD + 一个 PRD（bounce 分块后每命令只需一段） */
typedef struct ahci_cmd_table
{
    uint8_t cfis[64];
    uint8_t acmd[16];
    uint8_t rsv[48];
    ahci_prd_t prdt[1];
} ahci_cmd_table_t;

#define AHCI_GHC_AE (1u << 31)
#define AHCI_BOHC_BOS (1u << 0)
#define AHCI_BOHC_OOS (1u << 1)
#define AHCI_CAP2_BOH (1u << 0)

#define AHCI_CMD_ST (1u << 0)  /* 开始处理命令列表 */
#define AHCI_CMD_FRE (1u << 4) /* 允许 FIS 接收 */
#define AHCI_CMD_FR (1u << 14) /* FIS 接收运行中 */
#define AHCI_CMD_CR (1u << 15) /* 命令处理运行中 */
#define AHCI_CMD_ICC_ACTIVE (1u << 28)

#define AHCI_SSTS_DET_MASK 0x0Fu
#define AHCI_SSTS_DET_PRESENT 0x03u /* 设备存在且 Phy 通信已建立 */
#define AHCI_SSTS_IPM_MASK 0xF00u
#define AHCI_SSTS_IPM_ACTIVE 0x100u

#define AHCI_TFD_BSY (1u << 7)
#define AHCI_TFD_DRQ (1u << 3)
#define AHCI_TFD_ERR (1u << 0)
#define AHCI_TFD_DF (1u << 5)

#define AHCI_IS_TFES (1u << 30) /* 任务文件错误状态 */

#define AHCI_HDR_WRITE (1u << 6)

/* bounce 缓冲：128KiB = 256 扇区，单命令 PRD 上限 4MiB 内，绰绰有余 */
#define AHCI_BOUNCE_SECTORS 256u
#define AHCI_BOUNCE_BYTES (AHCI_BOUNCE_SECTORS * ATA_SECTOR_SIZE)

#define AHCI_SPIN_TIMEOUT 10000000u
#define AHCI_READY_TIMEOUT 1000000u

#define ATA_ERR_IO -1
#define ATA_ERR_NODEV -2
#define ATA_ERR_INVAL -3
#define ATA_ERR_TIMEOUT -4

typedef struct ahci_drive
{
    int present;
    uint64_t sectors;
    ahci_port_t *port;
    /* 每端口两页 DMA 区：页 0 放命令列表(1KB)+FIS 区(其后 256B)，页 1 放命令表；
       恒等映射下物理地址即指针，分配返回值可直接两用 */
    uint64_t dma_phys;
    ahci_cmd_header_t *cmd_list;
    ahci_cmd_table_t *cmd_table;
    uint64_t cmd_table_phys;
} ahci_drive_t;

static ahci_drive_t g_drives[ATA_MAX_DRIVES];
static ahci_hba_t *g_hba;
static int g_ahci_ready;
static uint8_t g_boot_drive = ATA_NO_BOOT_DRIVE;
static spinlock_t g_ahci_lock = SPINLOCK_INIT;

/* 全局 bounce 缓冲（读写共用，命令串行下发，无并发竞争） */
static uint8_t *g_bounce;
static uint64_t g_bounce_phys;

static ahci_port_t *ahci_port_regs(ahci_hba_t *hba, int idx)
{
    return (ahci_port_t *)((uint8_t *)hba + 0x100 + (uint32_t)idx * 0x80);
}

/* 等端口任务文件空闲（BSY/DRQ 清零）。 */
static int ahci_wait_ready(ahci_port_t *port)
{
    uint32_t i;

    for (i = 0; i < AHCI_READY_TIMEOUT; i++)
    {
        if ((port->tfd & (AHCI_TFD_BSY | AHCI_TFD_DRQ)) == 0)
            return 0;
        cpu_pause();
    }
    return ATA_ERR_TIMEOUT;
}

/* 等当前命令完成：CI 位被硬件清零即完成；TFES/ERR/DF 视为 I/O 错误。 */
static int ahci_wait_done(ahci_port_t *port)
{
    uint32_t i;

    for (i = 0; i < AHCI_SPIN_TIMEOUT; i++)
    {
        if (port->is & AHCI_IS_TFES)
            return ATA_ERR_IO;
        if ((port->ci & 1u) == 0)
        {
            if (port->tfd & (AHCI_TFD_ERR | AHCI_TFD_DF))
                return ATA_ERR_IO;
            return 0;
        }
        cpu_pause();
    }
    return ATA_ERR_TIMEOUT;
}

/* 在命令表里写 Register Host-to-Device FIS（0x27）；count 为 16 位扇区数（DMA EXT 语义）。 */
static void ahci_fill_fis(ahci_cmd_table_t *table, uint8_t cmd, uint64_t lba, uint32_t count)
{
    uint8_t *fis = table->cfis;

    kernel_memset(table, 0, (uint32_t)sizeof(*table));
    fis[0] = 0x27; /* FIS 类型：Register H2D */
    fis[1] = 0x80; /* C=1：更新命令寄存器 */
    fis[2] = cmd;
    fis[4] = (uint8_t)(lba & 0xFF);
    fis[5] = (uint8_t)((lba >> 8) & 0xFF);
    fis[6] = (uint8_t)((lba >> 16) & 0xFF);
    fis[7] = 0x40; /* LBA 模式 */
    fis[8] = (uint8_t)((lba >> 24) & 0xFF);
    fis[9] = (uint8_t)((lba >> 32) & 0xFF);
    fis[10] = (uint8_t)((lba >> 40) & 0xFF);
    fis[12] = (uint8_t)(count & 0xFF);
    fis[13] = (uint8_t)((count >> 8) & 0xFF);
}

/* 备好命令头/PRD 并下发一条命令，随后同步等待完成。data_phys 为 0 表示无数据传输（如 FLUSH）。 */
static int ahci_exec(ahci_drive_t *drv, int write, uint32_t data_bytes)
{
    ahci_cmd_header_t *hdr = drv->cmd_list; /* 只用第 0 个命令槽 */
    ahci_cmd_table_t *table = drv->cmd_table;
    ahci_port_t *port = drv->port;
    int rc;

    rc = ahci_wait_ready(port);
    if (rc != 0)
        return rc;

    hdr->flags = 5 /* CFL=5 双字 */ | (write ? AHCI_HDR_WRITE : 0);
    hdr->prdtl = (data_bytes > 0) ? 1 : 0;
    hdr->prdbc = 0;
    hdr->ctba = (uint32_t)(drv->cmd_table_phys & 0xFFFFFFFFu);
    hdr->ctbau = (uint32_t)(drv->cmd_table_phys >> 32);
    if (data_bytes > 0)
    {
        table->prdt[0].dba = (uint32_t)(g_bounce_phys & 0xFFFFFFFFu);
        table->prdt[0].dbau = (uint32_t)(g_bounce_phys >> 32);
        table->prdt[0].rsv = 0;
        table->prdt[0].dbc = data_bytes - 1;
    }

    port->is = 0xFFFFFFFFu; /* 清历史中断状态位（写 1 清） */
    port->ci = 1u;          /* 下发槽 0 */
    return ahci_wait_done(port);
}

/* IDENTIFY DEVICE(0xEC)：借 bounce 前 512B 收取，解析 LBA48/28 扇区数。 */
static int ahci_identify(ahci_drive_t *drv)
{
    const uint16_t *id = (const uint16_t *)g_bounce;
    uint64_t sectors48, sectors28;
    int rc;

    ahci_fill_fis(drv->cmd_table, 0xEC, 0, 0);
    rc = ahci_exec(drv, 0, ATA_SECTOR_SIZE);
    if (rc != 0)
        return rc;

    sectors48 = (uint64_t)id[100] | ((uint64_t)id[101] << 16) |
                ((uint64_t)id[102] << 32) | ((uint64_t)id[103] << 48);
    sectors28 = (uint64_t)id[60] | ((uint64_t)id[61] << 16);
    drv->sectors = sectors48 ? sectors48 : sectors28;
    return drv->sectors ? 0 : ATA_ERR_NODEV;
}

/* 停端口命令处理/FIS 接收（换绑自有 DMA 区之前必须停机，含固件已启动的情形）。 */
static void ahci_port_stop(ahci_port_t *port)
{
    uint32_t i;

    port->cmd &= ~AHCI_CMD_ST;
    for (i = 0; i < AHCI_READY_TIMEOUT; i++)
    {
        if ((port->cmd & AHCI_CMD_CR) == 0)
            break;
        cpu_pause();
    }
    port->cmd &= ~AHCI_CMD_FRE;
    for (i = 0; i < AHCI_READY_TIMEOUT; i++)
    {
        if ((port->cmd & AHCI_CMD_FR) == 0)
            break;
        cpu_pause();
    }
}

/* 初始化单个端口：绑定 DMA 区、清错、启动，再 IDENTIFY 确认盘存在。 */
static int ahci_port_init(ahci_drive_t *drv, ahci_port_t *port)
{
    uint64_t mem;
    uint32_t ssts;

    ssts = port->ssts;
    if ((ssts & AHCI_SSTS_DET_MASK) == 0)
    {
        return ATA_ERR_NODEV;
    }
    if ((ssts & AHCI_SSTS_DET_MASK) != AHCI_SSTS_DET_PRESENT ||
        (ssts & AHCI_SSTS_IPM_MASK) != AHCI_SSTS_IPM_ACTIVE)
    {
        port->sctl = (port->sctl & ~0xFu) | 1u;
        {
            uint32_t i;
            for (i = 0; i < 100000; i++)
                cpu_pause();
        }
        port->sctl &= ~0xFu;
        {
            uint32_t i;
            for (i = 0; i < AHCI_READY_TIMEOUT; i++)
            {
                ssts = port->ssts;
                if ((ssts & AHCI_SSTS_DET_MASK) == AHCI_SSTS_DET_PRESENT)
                    break;
                cpu_pause();
            }
        }
        if ((ssts & AHCI_SSTS_DET_MASK) != AHCI_SSTS_DET_PRESENT ||
            (ssts & AHCI_SSTS_IPM_MASK) != AHCI_SSTS_IPM_ACTIVE)
            return ATA_ERR_NODEV;
    }

    ahci_port_stop(port);

    mem = alloc_pages(2);
    if (mem == PMM_INVALID_ADDR)
        return ATA_ERR_IO;
    kernel_memset((void *)(uintptr_t)mem, 0, 2 * 4096);

    drv->port = port;
    drv->dma_phys = mem;
    drv->cmd_list = (ahci_cmd_header_t *)(uintptr_t)mem;
    drv->cmd_table = (ahci_cmd_table_t *)(uintptr_t)(mem + 4096);
    drv->cmd_table_phys = mem + 4096;

    port->clb = (uint32_t)(mem & 0xFFFFFFFFu);
    port->clbu = (uint32_t)(mem >> 32);
    port->fb = (uint32_t)((mem + 1024) & 0xFFFFFFFFu);
    port->fbu = (uint32_t)((mem + 1024) >> 32);
    port->serr = 0xFFFFFFFFu; /* 清 SATA 错误诊断位 */
    port->is = 0xFFFFFFFFu;
    port->cmd |= AHCI_CMD_FRE;
    port->cmd |= AHCI_CMD_ICC_ACTIVE;
    port->cmd |= AHCI_CMD_ST;

    if (ahci_wait_ready(port) != 0)
        return ATA_ERR_TIMEOUT;
    return ahci_identify(drv);
}

static int ahci_init(void)
{
    const pci_dev_t *dev = NULL;
    uint64_t bounce;
    int i;

    if (g_ahci_ready)
        return 0;

    /* 按类码找 AHCI 控制器（01h 存储 / 06h SATA） */
    for (i = 0; i < pci_count(); i++)
    {
        const pci_dev_t *d = pci_get(i);

        if (d && d->class_code == 0x01 && d->subclass == 0x06)
        {
            dev = d;
            break;
        }
    }
    if (!dev)
    {
        log_failure("AHCI", "no AHCI controller found\n");
        return ATA_ERR_NODEV;
    }
    if (!dev->bars[5].present || dev->bars[5].is_io || dev->bars[5].addr == 0)
    {
        log_failure("AHCI", "BAR5(ABAR) missing\n");
        return ATA_ERR_NODEV;
    }

    pci_enable(dev, PCI_CMD_MEM_SPACE | PCI_CMD_BUS_MASTER);

    /* ABAR 恒等映射（与 virtio-gpu 的 MMIO 映射方式一致） */
    {
        uint64_t pa = dev->bars[5].addr & ~(4096ULL - 1);
        uint64_t end = (dev->bars[5].addr + dev->bars[5].size + 4096ULL - 1) &
                       ~(4096ULL - 1);

        for (; pa < end; pa += 4096)
        {
            if (map_page(pa, pa, PTE_PRESENT | PTE_WRITABLE | PTE_WRITE_THROUGH) != 0)
            {
                log_failure("AHCI", "map ABAR failed\n");
                return ATA_ERR_IO;
            }
        }
        g_hba = (ahci_hba_t *)(uintptr_t)dev->bars[5].addr;
    }

    /* bounce 缓冲：32 页连续物理内存（128KiB） */
    bounce = alloc_pages(AHCI_BOUNCE_BYTES / 4096);
    if (bounce == PMM_INVALID_ADDR)
    {
        log_failure("AHCI", "alloc bounce buffer failed\n");
        return ATA_ERR_IO;
    }
    g_bounce_phys = bounce;
    g_bounce = (uint8_t *)(uintptr_t)bounce;
    kernel_memset(g_bounce, 0, AHCI_BOUNCE_BYTES);

    /* 使能 AHCI；如固件还持有 BIOS 所有权则先走 BOHC 交接 */
    g_hba->ghc |= AHCI_GHC_AE;
    if ((g_hba->cap2 & AHCI_CAP2_BOH) && (g_hba->bohc & AHCI_BOHC_BOS))
    {
        uint32_t spin;

        g_hba->bohc |= AHCI_BOHC_OOS;
        for (spin = 0; spin < AHCI_READY_TIMEOUT; spin++)
        {
            if ((g_hba->bohc & AHCI_BOHC_BOS) == 0)
                break;
            cpu_pause();
        }
    }

    /* 逐端口探测（盘号=端口号，上限 ATA_MAX_DRIVES）；未接盘的端口自动跳过 */
    for (i = 0; i < ATA_MAX_DRIVES; i++)
    {
        ahci_drive_t *drv = &g_drives[i];

        if ((g_hba->pi & (1u << i)) == 0)
            continue;
        if (ahci_port_init(drv, ahci_port_regs(g_hba, i)) != 0 || drv->sectors == 0)
        {
            drv->present = 0;
            drv->sectors = 0;
            continue;
        }
        drv->present = 1;
        if (g_boot_drive == ATA_NO_BOOT_DRIVE)
            g_boot_drive = (uint8_t)i;
        log_success("AHCI", "port %d: %lu sectors (%lu MB)\n", i,
                    (unsigned long)drv->sectors,
                    (unsigned long)(drv->sectors / 2048));
    }

    g_ahci_ready = 1;
    log_success("AHCI", "ready boot=%d mode=DMA(bounce 128K)\n", g_boot_drive);
    return 0;
}

/* 读写通路：整请求按 bounce 大小分块，写先拷入、读后拷出，命令串行下发。 */
static int ahci_rw(uint8_t drive, uint64_t lba, uint32_t sectors, void *buf, int write)
{
    ahci_drive_t *drv;
    uint8_t *p = (uint8_t *)buf;
    uint64_t flags;
    int rc = 0;

    if (drive >= ATA_MAX_DRIVES || buf == NULL)
        return ATA_ERR_INVAL;
    if (sectors == 0)
        return 0;
    drv = &g_drives[drive];
    if (!drv->present)
        return ATA_ERR_NODEV;
    if (lba + sectors > drv->sectors)
        return ATA_ERR_INVAL;

    flags = spin_lock_irqsave(&g_ahci_lock);
    while (sectors > 0 && rc == 0)
    {
        uint32_t chunk = sectors > AHCI_BOUNCE_SECTORS ? AHCI_BOUNCE_SECTORS : sectors;
        uint32_t bytes = chunk * ATA_SECTOR_SIZE;

        if (write)
            kernel_memcpy(g_bounce, p, bytes);
        ahci_fill_fis(drv->cmd_table, write ? 0x35 /* WRITE DMA EXT */ : 0x25 /* READ DMA EXT */,
                      lba, chunk);
        rc = ahci_exec(drv, write, bytes);
        if (rc == 0 && !write)
            kernel_memcpy(p, g_bounce, bytes);

        lba += chunk;
        sectors -= chunk;
        p += bytes;
    }
    spin_unlock_irqrestore(&g_ahci_lock, flags);
    return rc;
}

static int ahci_read_sectors(uint8_t drive, uint64_t lba, uint32_t sectors, void *buf)
{
    return ahci_rw(drive, lba, sectors, buf, 0);
}

static int ahci_write_sectors(uint8_t drive, uint64_t lba, uint32_t sectors, const void *buf)
{
    return ahci_rw(drive, lba, sectors, (void *)buf, 1);
}

static int ahci_flush(uint8_t drive)
{
    ahci_drive_t *drv;
    uint64_t flags;
    int rc;

    if (drive >= ATA_MAX_DRIVES)
        return ATA_ERR_INVAL;
    drv = &g_drives[drive];
    if (!drv->present)
        return ATA_ERR_NODEV;

    flags = spin_lock_irqsave(&g_ahci_lock);
    ahci_fill_fis(drv->cmd_table, 0xEA /* FLUSH CACHE EXT */, 0, 0);
    rc = ahci_exec(drv, 0, 0);
    spin_unlock_irqrestore(&g_ahci_lock, flags);
    return rc;
}

static uint64_t ahci_drive_sectors(uint8_t drive)
{
    if (drive >= ATA_MAX_DRIVES)
        return 0;
    if (!g_drives[drive].present)
        return 0;
    return g_drives[drive].sectors;
}

static uint8_t ahci_boot_drive(void)
{
    return g_boot_drive;
}

const ata_ops_t ata_ahci_ops = {
    .name = "ahci",
    .init = ahci_init,
    .read_sectors = ahci_read_sectors,
    .write_sectors = ahci_write_sectors,
    .flush = ahci_flush,
    .drive_sectors = ahci_drive_sectors,
    .boot_drive = ahci_boot_drive,
};
