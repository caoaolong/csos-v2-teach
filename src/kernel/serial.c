#include <kernel/kernel.h>
#include <kernel/serial.h>
#include <kernel/spinlock.h>
#include <kernel/vdev.h>

static spinlock_t g_serial_lock = SPINLOCK_INIT;

static void serial_putchar(char c)
{
    if (c == '\n')
    {
        serial_putchar('\r');
    }

    while ((inb(COM1 + 5) & 0x20) == 0)
        ;

    outb(COM1, (uint8_t)c);
}

/* VGA 文本镜像：仅裸机文本模式调试用；80x25=2000 格写满即回卷。
 * cursor 若不设上限会随串口输出无限增长，写穿 VGA 窗口
 * （0xB8000+2*cursor）一路推进到内核物理内存。 */
#define VGA_TEXT_CELLS (80 * 25)

static void serial_write_bytes(const char *s)
{
    static size_t cursor = 0;

    for (; *s; s++)
    {
        if (cursor >= VGA_TEXT_CELLS)
            cursor = 0;
        VGA_ADDR[cursor++] = (uint16_t)*s | 0x0F00;
        serial_putchar(*s);
    }
}

void serial_init()
{
    outb(COM1 + 1, 0x00); /* 关闭中断 */
    outb(COM1 + 3, 0x80); /* 打开 DLAB */
    outb(COM1 + 0, 0x03); /* 38400 波特率 */
    outb(COM1 + 1, 0x00);
    outb(COM1 + 3, 0x03); /* 8N1 */
    outb(COM1 + 2, 0xC7); /* 启用 FIFO */
    outb(COM1 + 4, 0x0B); /* 使能 IRQ、RTS/DSR */
}

void put_string(const char *s)
{
    uint64_t flags;

    flags = spin_lock_irqsave(&g_serial_lock);
    serial_write_bytes(s);
    spin_unlock_irqrestore(&g_serial_lock, flags);
}

int fput_string(const char *fmt, ...)
{
    static char buf[1024];
    va_list args;
    int i;

    uint64_t flags;
    flags = spin_lock_irqsave(&g_serial_lock);
    va_start(args, fmt);
    i = vsprintf(buf, fmt, args);
    va_end(args);
    serial_write_bytes(buf);
    spin_unlock_irqrestore(&g_serial_lock, flags);

    return i;
}

static int64_t ttyS0_read(vdev_t *dev, vfs_file_t *f, void *buf, uint64_t len)
{
    uint8_t *p = (uint8_t *)buf;
    uint64_t n = 0;
    uint64_t flags;

    (void)dev;
    (void)f;
    if (len == 0)
        return 0;

    flags = spin_lock_irqsave(&g_serial_lock);
    while (n < len && (inb(COM1 + 5) & 0x01)) /* LSR 有数据 */
        p[n++] = inb(COM1 + 0);               /* 读 RBR */
    spin_unlock_irqrestore(&g_serial_lock, flags);

    return n ? (int64_t)n : VFS_ERR_AGAIN;
}

static int64_t ttyS0_write(vdev_t *dev, vfs_file_t *f, const void *buf, uint64_t len)
{
    const uint8_t *p = (const uint8_t *)buf;
    uint64_t i;
    uint64_t flags;

    (void)dev;
    (void)f;

    flags = spin_lock_irqsave(&g_serial_lock);
    for (i = 0; i < len; i++)
        serial_putchar((char)p[i]);
    spin_unlock_irqrestore(&g_serial_lock, flags);
    return (int64_t)len;
}

static const vdev_char_ops_t g_ttyS0_ops = {
    .read = ttyS0_read,
    .write = ttyS0_write,
};

void serial_write_raw(const void *buf, uint64_t len)
{
    const uint8_t *p = (const uint8_t *)buf;
    uint64_t i;
    uint64_t flags;

    if (buf == NULL || len == 0)
        return;

    flags = spin_lock_irqsave(&g_serial_lock);
    for (i = 0; i < len; i++)
        serial_putchar((char)p[i]);
    spin_unlock_irqrestore(&g_serial_lock, flags);
}

static vdev_t g_ttyS0 = {
    .name = "ttyS0",
    .type = VDEV_CHAR,
    .major = VDEV_MAJOR_TTY,
    .minor = 0,
    .ops = &g_ttyS0_ops,
};

void init_serial_dev()
{
    if (vdev_register(&g_ttyS0) != VFS_OK)
        put_string("[SERIAL] register ttyS0 failed\n");
}