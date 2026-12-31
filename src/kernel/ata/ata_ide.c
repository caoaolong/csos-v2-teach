/* IDE 兼容后端：经典 IDE 控制器接口（主 0x1F0 / 从 0x170 任务文件寄存器），
 * 数据经 PIO 方式逐字搬运（ide_insw/ide_outsw）；与 ata_ahci.c 的 AHCI 后端
 * 同为 ata_ops_t 实现，由 csos.cfg 的 disk=ide|ahci 选择，默认/回退为本后端。 */
#include <kernel/ata/ata.h>
#include <kernel/kernel.h>
#include <kernel/serial.h>
#include <kernel/spinlock.h>
#include <kernel/cpu.h>
#include <kernel/string.h>

#define IDE_PRIMARY_IO 0x1F0u
#define IDE_PRIMARY_CTRL 0x3F6u
#define IDE_SECONDARY_IO 0x170u
#define IDE_SECONDARY_CTRL 0x376u

#define REG_DATA(io) ((uint16_t)((io) + 0))
#define REG_ERR(io) ((uint16_t)((io) + 1))
#define REG_FEAT(io) ((uint16_t)((io) + 1))
#define REG_COUNT(io) ((uint16_t)((io) + 2))
#define REG_LBA_LO(io) ((uint16_t)((io) + 3))
#define REG_LBA_MID(io) ((uint16_t)((io) + 4))
#define REG_LBA_HI(io) ((uint16_t)((io) + 5))
#define REG_DRIVE(io) ((uint16_t)((io) + 6))
#define REG_STATUS(io) ((uint16_t)((io) + 7))
#define REG_CMD(io) ((uint16_t)((io) + 7))

#define ST_ERR 0x01u
#define ST_DRQ 0x08u
#define ST_SRV 0x10u
#define ST_DF 0x20u
#define ST_RDY 0x40u
#define ST_BSY 0x80u

#define CMD_READ_PIO 0x20u
#define CMD_READ_PIO_EXT 0x24u
#define CMD_WRITE_PIO 0x30u
#define CMD_WRITE_PIO_EXT 0x34u
#define CMD_FLUSH 0xE7u
#define CMD_FLUSH_EXT 0xEAu
#define CMD_IDENTIFY 0xECu
#define CMD_PACKET 0xA0u

#define ATAPI_SECTOR_SIZE 2048u
#define ATAPI_MAX_BYTE_COUNT 0xFFFEu

#define CLAMP_MAX_SECTORS 256u
#define IDE_TIMEOUT 1000000

#define ATA_ERR_IO -1
#define ATA_ERR_NODEV -2
#define ATA_ERR_INVAL -3
#define ATA_ERR_TIMEOUT -4

typedef struct ide_drive
{
    int present;
    int atapi;
    int lba48;
    uint64_t sectors;
    uint64_t cd_blocks;
    uint32_t cd_cache_lba;
    int cd_cache_valid;
    uint8_t cd_cache[ATAPI_SECTOR_SIZE];
    char model[41];
    uint16_t io;
    uint16_t ctrl;
    uint8_t slave;
} ide_drive_t;

static ide_drive_t g_drives[ATA_MAX_DRIVES];
static uint8_t g_boot_drive = ATA_NO_BOOT_DRIVE;
static int g_ide_ready;
static spinlock_t g_ide_lock = SPINLOCK_INIT;

static inline void ide_insw(uint16_t port, uint16_t *buf, uint32_t words)
{
    __asm__ volatile("rep insw"
                     : "+D"(buf), "+c"(words)
                     : "d"(port)
                     : "memory");
}

static inline void ide_outsw(uint16_t port, const uint16_t *buf, uint32_t words)
{
    uint16_t *tmp = (uint16_t *)(uintptr_t)buf;
    __asm__ volatile("rep outsw"
                     : "+S"(tmp), "+c"(words)
                     : "d"(port)
                     : "memory");
}

static inline void ide_delay400ns(uint16_t ctrl)
{
    (void)inb(ctrl);
    (void)inb(ctrl);
    (void)inb(ctrl);
    (void)inb(ctrl);
}

static void ide_select(uint16_t io, uint16_t ctrl, uint8_t slave)
{
    outb(REG_DRIVE(io), (uint8_t)(0xA0 | (slave << 4)));
    ide_delay400ns(ctrl);
}

static int ide_wait_not_busy(uint16_t io)
{
    int i;

    for (i = 0; i < IDE_TIMEOUT; i++)
    {
        if (!(inb(REG_STATUS(io)) & ST_BSY))
            return 0;
        cpu_pause();
    }
    return ATA_ERR_TIMEOUT;
}

static int ide_wait_drq(uint16_t io)
{
    int i;
    uint8_t st;

    for (i = 0; i < IDE_TIMEOUT; i++)
    {
        st = inb(REG_STATUS(io));
        if (!(st & ST_BSY))
        {
            if (st & ST_ERR)
                return ATA_ERR_IO;
            if (st & ST_DF)
                return ATA_ERR_IO;
            if (st & ST_DRQ)
                return 0;
        }
        cpu_pause();
    }
    return ATA_ERR_TIMEOUT;
}

static int ide_wait_ready(uint16_t io)
{
    int rc = ide_wait_not_busy(io);

    if (rc != 0)
        return rc;
    if (inb(REG_STATUS(io)) & (ST_ERR | ST_DF))
        return ATA_ERR_IO;
    return 0;
}

static int ide_read_chunk(ide_drive_t *d, uint64_t lba, uint32_t n, void *buf)
{
    uint16_t io = d->io;
    uint16_t *p = (uint16_t *)buf;
    uint32_t i;
    uint8_t cmd;
    int rc;
    int use48 = 0;

    if (d->lba48 && (lba + (uint64_t)n) > 0x0FFFFFFFULL)
        use48 = 1;

    rc = ide_wait_not_busy(io);
    if (rc != 0)
        return rc;

    if (use48)
    {
        uint16_t count16 = (uint16_t)n;

        outb(REG_DRIVE(io), (uint8_t)(0x40 | (d->slave << 4)));
        ide_delay400ns(d->ctrl);
        outb(REG_FEAT(io), 0);
        outb(REG_COUNT(io), (uint8_t)(count16 >> 8));
        outb(REG_LBA_LO(io), (uint8_t)(lba >> 24));
        outb(REG_LBA_MID(io), (uint8_t)(lba >> 32));
        outb(REG_LBA_HI(io), (uint8_t)(lba >> 40));
        outb(REG_COUNT(io), (uint8_t)count16);
        outb(REG_LBA_LO(io), (uint8_t)lba);
        outb(REG_LBA_MID(io), (uint8_t)(lba >> 8));
        outb(REG_LBA_HI(io), (uint8_t)(lba >> 16));
        cmd = CMD_READ_PIO_EXT;
    }
    else
    {
        uint8_t count8 = (n == 256) ? 0 : (uint8_t)n;

        outb(REG_DRIVE(io), (uint8_t)(0xE0 | (d->slave << 4) | ((lba >> 24) & 0x0F)));
        outb(REG_FEAT(io), 0);
        outb(REG_COUNT(io), count8);
        outb(REG_LBA_LO(io), (uint8_t)lba);
        outb(REG_LBA_MID(io), (uint8_t)(lba >> 8));
        outb(REG_LBA_HI(io), (uint8_t)(lba >> 16));
        cmd = CMD_READ_PIO;
    }

    outb(REG_CMD(io), cmd);

    for (i = 0; i < n; i++)
    {
        rc = ide_wait_drq(io);
        if (rc != 0)
            return rc;
        ide_insw(REG_DATA(io), p, ATA_SECTOR_SIZE / 2);
        p += ATA_SECTOR_SIZE / 2;
    }
    return 0;
}

static int atapi_packet(ide_drive_t *d, const uint8_t *cdb, void *buf, uint32_t len)
{
    uint16_t io = d->io;
    uint16_t pkt[6];
    uint8_t *out = (uint8_t *)buf;
    uint32_t done = 0;
    int i, rc;

    for (i = 0; i < 6; i++)
        pkt[i] = (uint16_t)((uint16_t)cdb[i * 2] |
                            ((uint16_t)cdb[i * 2 + 1] << 8));

    rc = ide_wait_not_busy(io);
    if (rc != 0)
        return rc;

    outb(REG_DRIVE(io), (uint8_t)(0xE0 | (d->slave << 4)));
    ide_delay400ns(d->ctrl);
    outb(REG_FEAT(io), 0);
    outb(REG_COUNT(io), 0);
    outb(REG_LBA_LO(io), 0);
    outb(REG_LBA_MID(io), (uint8_t)(ATAPI_MAX_BYTE_COUNT & 0xFF));
    outb(REG_LBA_HI(io), (uint8_t)(ATAPI_MAX_BYTE_COUNT >> 8));
    outb(REG_CMD(io), CMD_PACKET);

    rc = ide_wait_drq(io);
    if (rc != 0)
        return rc;
    ide_outsw(REG_DATA(io), pkt, 6);

    while (done < len)
    {
        uint32_t byte_count;
        uint32_t words;

        rc = ide_wait_drq(io);
        if (rc != 0)
            return rc;
        byte_count = (uint32_t)inb(REG_LBA_MID(io)) |
                     ((uint32_t)inb(REG_LBA_HI(io)) << 8);
        if (byte_count == 0 || byte_count > len - done)
            byte_count = len - done;
        words = byte_count / 2;
        if (words == 0)
            return ATA_ERR_IO;
        ide_insw(REG_DATA(io), (uint16_t *)(void *)(out + done), words);
        done += words * 2;
    }

    rc = ide_wait_not_busy(io);
    if (rc != 0)
        return rc;
    if (inb(REG_STATUS(io)) & (ST_ERR | ST_DF))
        return ATA_ERR_IO;
    return 0;
}

static int atapi_read_capacity(ide_drive_t *d)
{
    uint8_t cdb[12];
    uint8_t cap[8];
    uint32_t last;
    uint32_t block_len;
    int rc;

    kernel_memset(cdb, 0, (uint32_t)sizeof(cdb));
    cdb[0] = 0x25; /* READ CAPACITY(10) */
    rc = atapi_packet(d, cdb, cap, (uint32_t)sizeof(cap));
    if (rc != 0)
        return rc;
    last = ((uint32_t)cap[0] << 24) | ((uint32_t)cap[1] << 16) |
           ((uint32_t)cap[2] << 8) | (uint32_t)cap[3];
    block_len = ((uint32_t)cap[4] << 24) | ((uint32_t)cap[5] << 16) |
                ((uint32_t)cap[6] << 8) | (uint32_t)cap[7];
    if (block_len != ATAPI_SECTOR_SIZE)
        return ATA_ERR_NODEV;
    d->cd_blocks = (uint64_t)last + 1;
    d->cd_cache_valid = 0;
    return 0;
}

static int atapi_read_block(ide_drive_t *d, uint32_t lba, void *buf)
{
    uint8_t cdb[12];

    kernel_memset(cdb, 0, (uint32_t)sizeof(cdb));
    cdb[0] = 0x28; /* READ(10) */
    cdb[2] = (uint8_t)(lba >> 24);
    cdb[3] = (uint8_t)(lba >> 16);
    cdb[4] = (uint8_t)(lba >> 8);
    cdb[5] = (uint8_t)lba;
    cdb[8] = 1; /* one 2048-byte block */
    return atapi_packet(d, cdb, buf, ATAPI_SECTOR_SIZE);
}

static int atapi_read_sectors(ide_drive_t *d, uint64_t lba, uint32_t n, void *buf)
{
    uint8_t *p = (uint8_t *)buf;
    const uint32_t per_block = ATAPI_SECTOR_SIZE / ATA_SECTOR_SIZE;

    while (n > 0)
    {
        uint64_t block = lba / per_block;
        uint32_t off = (uint32_t)(lba % per_block) * ATA_SECTOR_SIZE;
        uint32_t bytes = ATAPI_SECTOR_SIZE - off;
        uint32_t take;
        int rc;

        if (block >= d->cd_blocks)
            return ATA_ERR_INVAL;
        if (bytes > n * ATA_SECTOR_SIZE)
            bytes = n * ATA_SECTOR_SIZE;
        if (!d->cd_cache_valid || d->cd_cache_lba != (uint32_t)block)
        {
            rc = atapi_read_block(d, (uint32_t)block, d->cd_cache);
            if (rc != 0)
            {
                d->cd_cache_valid = 0;
                return rc;
            }
            d->cd_cache_lba = (uint32_t)block;
            d->cd_cache_valid = 1;
        }
        kernel_memcpy(p, d->cd_cache + off, bytes);
        take = bytes / ATA_SECTOR_SIZE;
        p += bytes;
        lba += take;
        n -= take;
    }
    return 0;
}

static int ide_write_chunk(ide_drive_t *d, uint64_t lba, uint32_t n, const void *buf)
{
    uint16_t io = d->io;
    const uint16_t *p = (const uint16_t *)buf;
    uint32_t i;
    uint8_t cmd;
    int rc;
    int use48 = 0;

    if (d->lba48 && (lba + (uint64_t)n) > 0x0FFFFFFFULL)
        use48 = 1;

    rc = ide_wait_not_busy(io);
    if (rc != 0)
        return rc;

    if (use48)
    {
        uint16_t count16 = (uint16_t)n;

        outb(REG_DRIVE(io), (uint8_t)(0x40 | (d->slave << 4)));
        ide_delay400ns(d->ctrl);
        outb(REG_FEAT(io), 0);
        outb(REG_COUNT(io), (uint8_t)(count16 >> 8));
        outb(REG_LBA_LO(io), (uint8_t)(lba >> 24));
        outb(REG_LBA_MID(io), (uint8_t)(lba >> 32));
        outb(REG_LBA_HI(io), (uint8_t)(lba >> 40));
        outb(REG_COUNT(io), (uint8_t)count16);
        outb(REG_LBA_LO(io), (uint8_t)lba);
        outb(REG_LBA_MID(io), (uint8_t)(lba >> 8));
        outb(REG_LBA_HI(io), (uint8_t)(lba >> 16));
        cmd = CMD_WRITE_PIO_EXT;
    }
    else
    {
        uint8_t count8 = (n == 256) ? 0 : (uint8_t)n;

        outb(REG_DRIVE(io), (uint8_t)(0xE0 | (d->slave << 4) | ((lba >> 24) & 0x0F)));
        outb(REG_FEAT(io), 0);
        outb(REG_COUNT(io), count8);
        outb(REG_LBA_LO(io), (uint8_t)lba);
        outb(REG_LBA_MID(io), (uint8_t)(lba >> 8));
        outb(REG_LBA_HI(io), (uint8_t)(lba >> 16));
        cmd = CMD_WRITE_PIO;
    }

    outb(REG_CMD(io), cmd);

    for (i = 0; i < n; i++)
    {
        rc = ide_wait_drq(io);
        if (rc != 0)
            return rc;
        ide_outsw(REG_DATA(io), p, ATA_SECTOR_SIZE / 2);
        p += ATA_SECTOR_SIZE / 2;
    }
    return 0;
}

static int ide_flush_drive(ide_drive_t *d)
{
    uint16_t io = d->io;
    int rc = ide_wait_not_busy(io);

    if (rc != 0)
        return rc;
    outb(REG_DRIVE(io), (uint8_t)(0xA0 | (d->slave << 4)));
    ide_delay400ns(d->ctrl);
    outb(REG_CMD(io), d->lba48 ? CMD_FLUSH_EXT : CMD_FLUSH);
    return ide_wait_not_busy(io);
}


static void ide_save_model(ide_drive_t *d, const uint16_t *id)
{
    int i;
    int end = 40;

    for (i = 0; i < 20; i++)
    {
        d->model[i * 2] = (char)(id[27 + i] >> 8);
        d->model[i * 2 + 1] = (char)(id[27 + i] & 0xFF);
    }
    d->model[40] = '\0';
    while (end > 0 && d->model[end - 1] == ' ')
        end--;
    d->model[end] = '\0';
}

static int ide_probe(uint16_t io, uint16_t ctrl, uint8_t slave, ide_drive_t *out)
{
    uint16_t id[256];
    uint8_t mid, hi, st;
    int i;

    out->present = 0;
    out->atapi = 0;
    out->io = io;
    out->ctrl = ctrl;
    out->slave = slave;

    ide_select(io, ctrl, slave);

    st = inb(REG_STATUS(io));
    if (st == 0x00 || st == 0xFF)
        return ATA_ERR_NODEV;

    if (st & ST_BSY)
    {
        if (ide_wait_not_busy(io) != 0)
            return ATA_ERR_TIMEOUT;
    }

    outb(REG_COUNT(io), 0);
    outb(REG_LBA_LO(io), 0);
    outb(REG_LBA_MID(io), 0);
    outb(REG_LBA_HI(io), 0);
    outb(REG_CMD(io), CMD_IDENTIFY);

    if (inb(REG_STATUS(io)) == 0)
        return ATA_ERR_NODEV;

    if (ide_wait_not_busy(io) != 0)
        return ATA_ERR_TIMEOUT;

    mid = inb(REG_LBA_MID(io));
    hi = inb(REG_LBA_HI(io));

    if ((mid == 0x14 && hi == 0xEB) || (mid == 0x69 && hi == 0x96))
    {
        out->present = 1;
        out->atapi = 1;
        return 0;
    }

    st = inb(REG_STATUS(io));
    if (st & ST_ERR)
        return ATA_ERR_NODEV;

    if (ide_wait_drq(io) != 0)
        return ATA_ERR_NODEV;

    ide_insw(REG_DATA(io), id, 256);

    out->present = 1;
    out->atapi = 0;
    out->lba48 = (id[83] & (1u << 10)) ? 1 : 0;
    out->sectors = ((uint32_t)id[61] << 16) | id[60];
    if (out->lba48)
    {
        uint64_t ext = 0;
        for (i = 3; i >= 0; i--)
            ext = (ext << 16) | id[100 + i];
        if (ext != 0)
            out->sectors = ext;
    }
    ide_save_model(out, id);
    return 0;
}

static int ide_init()
{
    static const uint16_t ios[2] = {IDE_PRIMARY_IO, IDE_SECONDARY_IO};
    static const uint16_t ctrls[2] = {IDE_PRIMARY_CTRL, IDE_SECONDARY_CTRL};
    int bus, s;
    int found = 0;

    if (g_ide_ready)
        return 0;

    kernel_memset(g_drives, 0, (uint32_t)sizeof(g_drives));
    g_boot_drive = ATA_NO_BOOT_DRIVE;

    for (bus = 0; bus < 2; bus++)
    {
        for (s = 0; s < 2; s++)
        {
            ide_drive_t *d = &g_drives[bus * 2 + s];
            int rc = ide_probe(ios[bus], ctrls[bus], (uint8_t)s, d);

            if (rc == 0 && d->present && !d->atapi && d->sectors != 0)
            {
                log_success("ATA-IDE", "drive=%d %s %s sectors=%llu model='%s'\n",
                            bus * 2 + s,
                            bus == 0 ? "primary" : "secondary",
                            s == 0 ? "master" : "slave",
                            d->sectors, d->model);
                if (g_boot_drive == ATA_NO_BOOT_DRIVE)
                    g_boot_drive = (uint8_t)(bus * 2 + s);
                found++;
            }
            else if (rc == 0 && d->present && d->atapi)
            {
                if (atapi_read_capacity(d) == 0 && d->cd_blocks != 0)
                {
                    log_success("ATA-IDE", "drive=%d %s %s ATAPI CD-ROM blocks=%llu\n",
                                bus * 2 + s,
                                bus == 0 ? "primary" : "secondary",
                                s == 0 ? "master" : "slave",
                                d->cd_blocks);
                    if (g_boot_drive == ATA_NO_BOOT_DRIVE)
                        g_boot_drive = (uint8_t)(bus * 2 + s);
                    found++;
                }
                else
                {
                    log_failure("ATA-IDE", "drive=%d ATAPI no media\n", bus * 2 + s);
                    d->present = 0;
                }
            }
        }
    }

    if (!found)
    {
        log_failure("ATA-IDE", "no ATA drives (QEMU: add -drive if=ide,index=N)\n");
        g_ide_ready = 1;
        return -2;
    }

    g_ide_ready = 1;
    log_success("ATA-IDE", "ready boot=%d mode=PIO LBA28/48\n", g_boot_drive);
    return 0;
}

static int ide_check(uint8_t drive, uint64_t lba, uint32_t sectors, const void *buf,
                     ide_drive_t **out, int writing)
{
    ide_drive_t *d;

    if (sectors == 0 || buf == NULL)
        return ATA_ERR_INVAL;
    if (drive >= ATA_MAX_DRIVES)
        return ATA_ERR_INVAL;
    d = &g_drives[drive];
    if (!g_ide_ready || !d->present)
        return ATA_ERR_NODEV;
    if (d->atapi)
    {
        uint64_t cap = d->cd_blocks * (ATAPI_SECTOR_SIZE / ATA_SECTOR_SIZE);

        if (writing || d->cd_blocks == 0)
            return ATA_ERR_NODEV;
        if (lba >= cap || (uint64_t)sectors > cap - lba)
            return ATA_ERR_INVAL;
        *out = d;
        return 0;
    }
    if (lba >= d->sectors || (uint64_t)sectors > d->sectors - lba)
        return ATA_ERR_INVAL;
    if (!d->lba48 && (lba + (uint64_t)sectors) > 0x0FFFFFFFULL)
        return ATA_ERR_INVAL;
    *out = d;
    return 0;
}

static int ide_read_sectors(uint8_t drive, uint64_t lba, uint32_t sectors, void *buf)
{
    ide_drive_t *d;
    uint8_t *p = (uint8_t *)buf;
    uint64_t flags;
    int rc;

    rc = ide_check(drive, lba, sectors, buf, &d, 0);
    if (rc != 0)
        return rc;

    flags = spin_lock_irqsave(&g_ide_lock);
    if (d->atapi)
    {
        rc = atapi_read_sectors(d, lba, sectors, buf);
        spin_unlock_irqrestore(&g_ide_lock, flags);
        return rc;
    }
    while (sectors > 0)
    {
        uint32_t n = sectors > CLAMP_MAX_SECTORS ? CLAMP_MAX_SECTORS : sectors;

        rc = ide_read_chunk(d, lba, n, p);
        if (rc != 0)
            break;
        lba += n;
        p += (uint64_t)n * ATA_SECTOR_SIZE;
        sectors -= n;
    }
    spin_unlock_irqrestore(&g_ide_lock, flags);
    return rc;
}

static int ide_write_sectors(uint8_t drive, uint64_t lba, uint32_t sectors, const void *buf)
{
    ide_drive_t *d;
    const uint8_t *p = (const uint8_t *)buf;
    uint64_t flags;
    int rc;

    rc = ide_check(drive, lba, sectors, buf, &d, 1);
    if (rc != 0)
        return rc;

    flags = spin_lock_irqsave(&g_ide_lock);
    while (sectors > 0)
    {
        uint32_t n = sectors > CLAMP_MAX_SECTORS ? CLAMP_MAX_SECTORS : sectors;

        rc = ide_write_chunk(d, lba, n, p);
        if (rc != 0)
            break;
        lba += n;
        p += (uint64_t)n * ATA_SECTOR_SIZE;
        sectors -= n;
    }
    if (rc == 0)
        rc = ide_flush_drive(d);
    spin_unlock_irqrestore(&g_ide_lock, flags);
    return rc;
}

static int ide_flush(uint8_t drive)
{
    ide_drive_t *d;
    uint64_t flags;
    int rc;

    if (drive >= ATA_MAX_DRIVES)
        return ATA_ERR_INVAL;
    d = &g_drives[drive];
    if (!g_ide_ready || !d->present)
        return ATA_ERR_NODEV;
    if (d->atapi)
        return 0;

    flags = spin_lock_irqsave(&g_ide_lock);
    rc = ide_flush_drive(d);
    spin_unlock_irqrestore(&g_ide_lock, flags);
    return rc;
}

static uint64_t ide_drive_sectors(uint8_t drive)
{
    if (drive >= ATA_MAX_DRIVES)
        return 0;
    if (!g_drives[drive].present)
        return 0;
    if (g_drives[drive].atapi)
        return g_drives[drive].cd_blocks * (ATAPI_SECTOR_SIZE / ATA_SECTOR_SIZE);
    return g_drives[drive].sectors;
}

static uint8_t ide_boot_drive(void)
{
    return g_boot_drive;
}

const ata_ops_t ata_ide_ops = {
    .name = "ide",
    .init = ide_init,
    .read_sectors = ide_read_sectors,
    .write_sectors = ide_write_sectors,
    .flush = ide_flush,
    .drive_sectors = ide_drive_sectors,
    .boot_drive = ide_boot_drive,
};
