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

/* VGA 文本镜像：ANSI CSI 转义序列（ESC [ ... final）只走串口，
 * 不上屏，否则裸机文本屏会被 "[32m" 之类污染。跨调用用静态状态
 * 衔接（转义序列可能被拆到两次调用里）。 */
static void vga_mirror_byte(uint8_t c)
{
    static int esc; /* 0=普通，1=刚见ESC，2=CSI参数中 */
    static size_t cursor = 0;

    if (esc == 0)
    {
        if (c == 0x1B)
        {
            esc = 1;
            return;
        }
    }
    else if (esc == 1)
    {
        if (c == '[')
        {
            esc = 2;
            return;
        }
        esc = 0; /* 非 CSI：吞掉 ESC，本字节按普通处理 */
    }
    else
    {
        if (c >= 0x40 && c <= 0x7E)
            esc = 0; /* CSI 终止字节，吞掉 */
        return;
    }
    if (cursor >= VGA_TEXT_CELLS)
        cursor = 0;
    VGA_ADDR[cursor++] = (uint16_t)c | 0x0F00;
}

static void serial_write_bytes(const char *s)
{
    for (; *s; s++)
    {
        vga_mirror_byte((uint8_t)*s);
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

/* 规范化日志：[SUCCESS]/[FAILURE] + 全大写模块名 + 消息。
 * SUCCESS 绿色、FAILURE 红色；VGA 镜像自动过滤转义序列。
 * 换行由调用方负责（与 fput_string 语义一致）。 */
#define LOG_GREEN "\x1b[32m"
#define LOG_RED "\x1b[31m"
#define LOG_RESET "\x1b[0m"

static void log_emit_mod(const char *mod)
{
    int n = 0;

    if (mod == NULL)
        mod = "?";
    while (mod[n] != '\0' && n < 31)
    {
        char c = mod[n];
        char u = (c >= 'a' && c <= 'z') ? (char)(c - ('a' - 'A')) : c;

        serial_putchar(u); /* 模块名纯文本，不走 VGA 镜像分支也无妨 */
        vga_mirror_byte((uint8_t)u);
        n++;
    }
}

static int log_status(int ok, const char *mod, const char *fmt, va_list ap)
{
    static char buf[1024];
    int i;
    uint64_t flags;

    flags = spin_lock_irqsave(&g_serial_lock);
    serial_write_bytes("[");
    serial_write_bytes(ok ? LOG_GREEN : LOG_RED);
    serial_write_bytes(ok ? "SUCCESS" : "FAILURE");
    serial_write_bytes(LOG_RESET);
    serial_write_bytes("] ");
    log_emit_mod(mod);
    serial_write_bytes(": ");
    i = vsprintf(buf, fmt, ap);
    serial_write_bytes(buf);
    spin_unlock_irqrestore(&g_serial_lock, flags);

    return i;
}

int log_success(const char *mod, const char *fmt, ...)
{
    va_list ap;
    int i;

    va_start(ap, fmt);
    i = log_status(1, mod, fmt, ap);
    va_end(ap);
    return i;
}

int log_failure(const char *mod, const char *fmt, ...)
{
    va_list ap;
    int i;

    va_start(ap, fmt);
    i = log_status(0, mod, fmt, ap);
    va_end(ap);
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
        log_failure("SERIAL", "register ttyS0 failed\n");
}