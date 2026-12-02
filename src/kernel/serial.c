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

#define VGA_TEXT_CELLS (80 * 25)

static void vga_mirror_byte(uint8_t c)
{
    static int esc;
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
        esc = 0;
    }
    else
    {
        if (c >= 0x40 && c <= 0x7E)
            esc = 0;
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
    outb(COM1 + 1, 0x00);
    outb(COM1 + 3, 0x80);
    outb(COM1 + 0, 0x03);
    outb(COM1 + 1, 0x00);
    outb(COM1 + 3, 0x03);
    outb(COM1 + 2, 0xC7);
    outb(COM1 + 4, 0x0B);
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

        serial_putchar(u);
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
    while (n < len && (inb(COM1 + 5) & 0x01))
        p[n++] = inb(COM1 + 0);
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