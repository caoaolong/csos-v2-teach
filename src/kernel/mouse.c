#include <stdbool.h>
#include <kernel/mouse.h>
#include <kernel/kbd.h>
#include <input.h>
#include <kernel/apic.h>
#include <kernel/apic/ioapic.h>
#include <kernel/kernel.h>
#include <kernel/serial.h>
#include <kernel/spinlock.h>
#include <kernel/timer.h>
#include <kernel/vdev.h>
#include <kernel/poll.h>
#include <abi.h>


#define AUX_DATA 0x60
#define AUX_STATUS 0x64
#define AUX_CMD 0x64

#define AUX_STAT_OBF (1u << 0)
#define AUX_STAT_IBF (1u << 1)
#define AUX_STAT_MOUSE (1u << 5)

#define AUX_CMD_ENABLE_PORT2 0xA8
#define AUX_CMD_WRITE_AUX 0xD4
#define AUX_CMD_READ_CFG 0x20
#define AUX_CMD_WRITE_CFG 0x60

#define AUX_REPLY_ACK 0xFA
#define AUX_REPLY_RESEND 0xFE

#define MOUSE_CMD_SET_SAMPLE 0xF3
#define MOUSE_CMD_GET_ID 0xF2
#define MOUSE_CMD_RESET 0xFF
#define MOUSE_CMD_DEFAULTS 0xF6
#define MOUSE_CMD_ENABLE 0xF4

#define MOUSE_EVENT_BUF 1024

static input_event_t g_mouse_buf[MOUSE_EVENT_BUF];
static uint32_t g_mouse_head;
static uint32_t g_mouse_tail;
static uint32_t g_mouse_count;
static spinlock_t g_mouse_lock = SPINLOCK_INIT;
static uint32_t g_mouse_buttons;

static uint8_t g_pkt[4];
static uint32_t g_pkt_idx;
static uint32_t g_pkt_len = 3;

static bool mouse_available;

static void mouse_wait_ibf_clear()
{
    int spins = 100000;

    while ((inb(AUX_STATUS) & AUX_STAT_IBF) != 0)
    {
        if (--spins == 0)
            return;
    }
}

static int mouse_read_byte()
{
    int spins = 100000;

    while ((inb(AUX_STATUS) & AUX_STAT_OBF) == 0)
    {
        if (--spins == 0)
            return -1;
    }
    return (int)inb(AUX_DATA);
}

static void mouse_write_aux(uint8_t cmd)
{
    mouse_wait_ibf_clear();
    outb(AUX_CMD, AUX_CMD_WRITE_AUX);
    mouse_wait_ibf_clear();
    outb(AUX_DATA, cmd);
}

static int mouse_cmd_ack(uint8_t cmd)
{
    int r;

    mouse_write_aux(cmd);
    r = mouse_read_byte();
    if (r == AUX_REPLY_RESEND)
    {
        mouse_write_aux(cmd);
        r = mouse_read_byte();
    }
    return r == AUX_REPLY_ACK ? 0 : -1;
}

static int mouse_set_sample_rate(uint8_t rate)
{
    if (mouse_cmd_ack(MOUSE_CMD_SET_SAMPLE) != 0)
        return -1;
    mouse_write_aux(rate);
    return mouse_read_byte() == AUX_REPLY_ACK ? 0 : -1;
}

static uint32_t mouse_probe_wheel(void)
{
    int id;

    if (mouse_set_sample_rate(200) != 0 ||
        mouse_set_sample_rate(100) != 0 ||
        mouse_set_sample_rate(80) != 0)
        return 3;
    if (mouse_cmd_ack(MOUSE_CMD_GET_ID) != 0)
        return 3;
    id = mouse_read_byte();
    return (id == 3 || id == 4) ? 4 : 3;
}

/* 处理一个 AUX 数据字节；凑满 3 字节包后入队 */
void mouse_handle_byte(uint8_t b)
{
    if (g_pkt_idx == 0 && (b & 0x08) == 0)
        return; /* 丢同步 */
    g_pkt[g_pkt_idx++] = b;
    if (g_pkt_idx < g_pkt_len)
        return;

    g_pkt_idx = 0;
    {
        int dx = (g_pkt[0] & 0x10) ? (int)g_pkt[1] - 256 : (int)g_pkt[1];
        int dy = (g_pkt[0] & 0x20) ? (int)g_pkt[2] - 256 : (int)g_pkt[2];
        int wheel = (g_pkt_len >= 4) ? (int)(int8_t)g_pkt[3] : 0;
        uint32_t buttons = g_pkt[0] & 0x07;
        uint32_t changed;
        uint64_t now;
        uint64_t flags;

        if (g_pkt[0] & 0x40)
            dx = dx >= 0 ? 255 : -255;
        if (g_pkt[0] & 0x80)
            dy = dy >= 0 ? 255 : -255;
        dy = -dy;

        now = uptime_ms();
        flags = spin_lock_irqsave(&g_mouse_lock);
        changed = buttons ^ g_mouse_buttons;
        g_mouse_buttons = buttons;
#define MOUSE_PUSH(t, c, v)                                     \
    do                                                          \
    {                                                           \
        if (g_mouse_count >= MOUSE_EVENT_BUF)                   \
        {                                                       \
            g_mouse_head = (g_mouse_head + 1) % MOUSE_EVENT_BUF; \
            g_mouse_count--;                                    \
        }                                                       \
        g_mouse_buf[g_mouse_tail].time_ms = now;                \
        g_mouse_buf[g_mouse_tail].type = (t);                   \
        g_mouse_buf[g_mouse_tail].code = (c);                   \
        g_mouse_buf[g_mouse_tail].value = (v);                  \
        g_mouse_tail = (g_mouse_tail + 1) % MOUSE_EVENT_BUF;    \
        g_mouse_count++;                                        \
    } while (0)
        if (dx != 0)
            MOUSE_PUSH(INPUT_EV_REL, INPUT_REL_X, dx);
        if (dy != 0)
            MOUSE_PUSH(INPUT_EV_REL, INPUT_REL_Y, dy);
        if (wheel != 0)
            MOUSE_PUSH(INPUT_EV_REL, INPUT_REL_WHEEL, wheel);
        if (changed & 0x01)
            MOUSE_PUSH(INPUT_EV_KEY, INPUT_BTN_LEFT,
                       (buttons & 0x01) ? INPUT_KEY_PRESS : INPUT_KEY_RELEASE);
        if (changed & 0x02)
            MOUSE_PUSH(INPUT_EV_KEY, INPUT_BTN_RIGHT,
                       (buttons & 0x02) ? INPUT_KEY_PRESS : INPUT_KEY_RELEASE);
        if (changed & 0x04)
            MOUSE_PUSH(INPUT_EV_KEY, INPUT_BTN_MIDDLE,
                       (buttons & 0x04) ? INPUT_KEY_PRESS : INPUT_KEY_RELEASE);
        MOUSE_PUSH(INPUT_EV_SYN, INPUT_SYN_REPORT, 0);
#undef MOUSE_PUSH
        spin_unlock_irqrestore(&g_mouse_lock, flags);
        poll_notify();
    }
}

void handler_mouse(exception_frame_t *frame)
{
    (void)frame;

    i8042_drain(); /* 与键盘共用 8042 输出口，统一排空后分派 */
    lapic_eoi();
}

void init_mouse()
{
    uint8_t cfg;
    int r;

    mouse_wait_ibf_clear();
    outb(AUX_CMD, AUX_CMD_ENABLE_PORT2);

    mouse_wait_ibf_clear();
    outb(AUX_CMD, AUX_CMD_READ_CFG);
    r = mouse_read_byte();
    if (r < 0)
    {
        log_failure("MOUSE", "no aux port, disabled\n");
        return;
    }
    cfg = (uint8_t)r;
    cfg |= (1u << 1);
    mouse_wait_ibf_clear();
    outb(AUX_CMD, AUX_CMD_WRITE_CFG);
    mouse_wait_ibf_clear();
    outb(AUX_DATA, cfg);

    mouse_write_aux(MOUSE_CMD_RESET);
    if (mouse_read_byte() != AUX_REPLY_ACK ||
        mouse_read_byte() != 0xAA || mouse_read_byte() != 0x00)
    {
        log_failure("MOUSE", "reset failed, disabled\n");
        return;
    }
    if (mouse_cmd_ack(MOUSE_CMD_DEFAULTS) != 0)
    {
        log_failure("MOUSE", "defaults failed, disabled\n");
        return;
    }
    g_pkt_idx = 0;
    g_pkt_len = mouse_probe_wheel();
    if (mouse_cmd_ack(MOUSE_CMD_ENABLE) != 0)
    {
        log_failure("MOUSE", "enable failed, disabled\n");
        return;
    }

    ioapic_route_isa_irq(MOUSE_ISA_IRQ, MOUSE_VECTOR, lapic_id());
    mouse_available = 1;
    log_success("MOUSE", "ready IRQ%u vector=%u\n",
                (unsigned)MOUSE_ISA_IRQ, (unsigned)MOUSE_VECTOR);
}

static int64_t mouse_read(vdev_t *dev, vfs_file_t *f, void *buf, uint64_t len)
{
    input_event_t *p = (input_event_t *)buf;
    uint64_t n = 0;
    uint64_t flags;

    (void)dev;
    (void)f;
    if (len == 0)
        return 0;
    len -= len % sizeof(input_event_t);
    if (len == 0)
        return VFS_ERR_INVAL;

    flags = spin_lock_irqsave(&g_mouse_lock);
    while (n < len && g_mouse_count > 0)
    {
        p[n / sizeof(input_event_t)] = g_mouse_buf[g_mouse_head];
        g_mouse_head = (g_mouse_head + 1) % MOUSE_EVENT_BUF;
        g_mouse_count--;
        n += sizeof(input_event_t);
    }
    spin_unlock_irqrestore(&g_mouse_lock, flags);

    return n ? (int64_t)n : VFS_ERR_AGAIN;
}

static int64_t mouse_write(vdev_t *dev, vfs_file_t *f, const void *buf, uint64_t len)
{
    (void)dev;
    (void)f;
    (void)buf;
    (void)len;
    return VFS_ERR_NOTSUP;
}

static int mouse_poll(vdev_t *dev, vfs_file_t *f, int events)
{
    uint64_t flags;
    int rev = 0;

    (void)dev;
    (void)f;
    flags = spin_lock_irqsave(&g_mouse_lock);
    if (g_mouse_count > 0)
        rev |= POLLIN;
    spin_unlock_irqrestore(&g_mouse_lock, flags);
    return rev & (events | POLLERR | POLLHUP);
}

static const vdev_char_ops_t g_mouse_ops = {
    .read = mouse_read,
    .write = mouse_write,
    .poll = mouse_poll,
};

static vdev_t g_mouse0 = {
    .name = "mouse0",
    .type = VDEV_CHAR,
    .major = VDEV_MAJOR_INPUT,
    .minor = 1,
    .ops = &g_mouse_ops,
};

void init_mouse_dev()
{
    if (!mouse_available)
    {
        put_string("[MOUSE] dev skipped (no mouse)\n");
        return;
    }
    if (vdev_register(&g_mouse0) != VFS_OK)
        log_failure("MOUSE", "register mouse0 failed\n");
}
