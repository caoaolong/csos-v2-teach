#include <kernel/usb/uhci.h>
#include <kernel/usb/hid_kbd.h>
#include <kernel/pci.h>
#include <kernel/kernel.h>
#include <kernel/cpu.h>
#include <kernel/serial.h>
#include <kernel/timer.h>
#include <kernel/memory/pmm.h>
#include <kernel/string.h>
#include <kernel/sched.h>

/* UHCI 主机控制器驱动（第一阶段：复位启动 + 同步控制传输 + 中断轮询）。
 * 约定：identity 映射下物理地址 == 虚拟地址，DMA 缓冲直接用内核页。
 * 所有传输同步阻塞（轮询 TD Active 位），无中断、无热插拔处理。
 * 后续演进（hub/批量/等时/异步）在本文件内加，不碰调用方。 */

typedef struct uhci_td
{
    volatile uint32_t link;
    volatile uint32_t status;
    volatile uint32_t token;
    volatile uint32_t buffer;
    uint32_t _r[4];
} uhci_td_t; /* 32 字节，16 字节对齐 */

typedef struct uhci_qh
{
    volatile uint32_t head;
    volatile uint32_t element;
    uint32_t _r[2];
} uhci_qh_t; /* 16 字节 */

#define UHCI_FRAMES 1024
#define UHCI_TD_N 16 /* 单次控制传输上限：1 SETUP + 14 数据 + 1 状态 */
#define UHCI_XFER_TIMEOUT_MS 2000
#define UHCI_PORTS 2

static uint16_t g_iobase;
static uint32_t *g_frames;  /* 1024 项，4KB 对齐 */
static uhci_qh_t *g_qh_ctl; /* 常驻骨架：control -> int -> TERM */
static uhci_qh_t *g_qh_int;
static uhci_td_t *g_tds;    /* 控制链 TD 池 */
static uhci_td_t *g_td_int; /* 中断端点 TD（独立，避免被控制链覆盖） */
static uint8_t *g_scratch;  /* 4KB：setup 包 + 控制数据 */
static uint8_t *g_intbuf;   /* 4KB：中断 IN 缓冲（只用前 8 字节） */

static int g_int_toggle;   /* 下一次中断 IN 用的 DATA 翻转 */
static uint8_t g_int_ep;   /* 中断 IN 端点号（如 0x81） */
static int g_int_mps;      /* 中断端点包长 */
static int g_int_interval; /* 轮询间隔（毫秒，来自端点描述符） */
static int g_int_low;      /* 低速设备 */
static int g_addr;         /* 已分配地址（0=未分配） */

static inline uint32_t uhci_phys(const void *p)
{
    return (uint32_t)(uintptr_t)p;
}

static inline uint16_t uhci_r16(uint16_t off)
{
    return inw((uint16_t)(g_iobase + off));
}

static inline void uhci_w16(uint16_t off, uint16_t v)
{
    outw((uint16_t)(g_iobase + off), v);
}

static inline void uhci_w32(uint16_t off, uint32_t v)
{
    outl((uint16_t)(g_iobase + off), v);
}

static inline uint32_t uhci_link(const void *p, int is_qh, int depth)
{
    uint32_t v = uhci_phys(p);

    if (depth)
        v |= UHCI_PTR_VF;
    if (is_qh)
        v |= UHCI_PTR_QH;
    return v;
}

/* 等待条件（轮询函数返回非零即成立），超时返回 -1 */
static int uhci_wait_ms(int (*cond)(void), uint64_t timeout_ms)
{
    uint64_t t0 = uptime_ms();

    for (;;)
    {
        if (cond())
            return 0;
        if (uptime_ms() - t0 > timeout_ms)
            return -1;
        cpu_pause();
    }
}

static int uhci_not_halted(void)
{
    return (uhci_r16(UHCI_USBSTS) & UHCI_STS_HCHALTED) == 0;
}

/* ---- 控制器复位启动 ---- */

static int uhci_reset(void)
{
    /* 主机控制器复位（自清） */
    uhci_w16(UHCI_USBCMD, UHCI_CMD_HCRESET);
    if (uhci_wait_ms(uhci_not_halted, 100) != 0)
    {
        /* HCRESET 期间 halted 属正常：等自清位消失 */
        uint64_t t0 = uptime_ms();

        while (uhci_r16(UHCI_USBCMD) & UHCI_CMD_HCRESET)
        {
            if (uptime_ms() - t0 > 100)
                return -1;
            cpu_pause();
        }
    }
    /* 全局复位：断言 50ms 后软件清除 */
    uhci_w16(UHCI_USBCMD, UHCI_CMD_GRESET);
    msleep(50);
    uhci_w16(UHCI_USBCMD, 0);
    msleep(10);
    return 0;
}

static int uhci_start(void)
{
    int i;

    for (i = 0; i < UHCI_FRAMES; i++)
        g_frames[i] = UHCI_PTR_TERM;
    /* 骨架链：每帧 control -> int -> TERM（vertical 初始为空） */
    g_qh_ctl->head = uhci_link(g_qh_int, 1, 0);
    g_qh_ctl->element = UHCI_PTR_TERM;
    g_qh_int->head = UHCI_PTR_TERM;
    g_qh_int->element = UHCI_PTR_TERM;
    for (i = 0; i < UHCI_FRAMES; i++)
        g_frames[i] = uhci_link(g_qh_ctl, 1, 0);
    uhci_w32(UHCI_FLBASEADD, uhci_phys(g_frames));
    uhci_w16(UHCI_FRNUM, 0);
    uhci_w16(UHCI_USBSTS, 0xFFFF); /* 清状态位 */
    uhci_w16(UHCI_USBCMD,
             (uint16_t)(UHCI_CMD_RS | UHCI_CMD_CF | UHCI_CMD_MAXP));
    if (uhci_wait_ms(uhci_not_halted, 100) != 0)
        return -1;
    return 0;
}

/* ---- 根集线器端口 ---- */

/* 复位并使能指定端口；*lowspeed 回填速度。成功返回 0 */
static int uhci_port_reset(int port, int *lowspeed)
{
    uint16_t s = uhci_r16((uint16_t)port);
    uint64_t t0;

    if ((s & UHCI_PORT_CONNECT) == 0)
        return -1; /* 无设备 */
    /* 清变化位（写 1 清，保留其它位） */
    uhci_w16((uint16_t)port, (uint16_t)(s | UHCI_PORT_CSC | UHCI_PORT_EN_CHG));
    /* 断言复位 50ms */
    uhci_w16((uint16_t)port, (uint16_t)(uhci_r16((uint16_t)port) | UHCI_PORT_RESET));
    msleep(50);
    uhci_w16((uint16_t)port, (uint16_t)(uhci_r16((uint16_t)port) & (uint16_t)~UHCI_PORT_RESET));
    msleep(20);
    /* 使能端口（部分控制器复位后自使能，显式置位无害） */
    uhci_w16((uint16_t)port, (uint16_t)(uhci_r16((uint16_t)port) | UHCI_PORT_ENABLE));
    t0 = uptime_ms();
    while ((uhci_r16((uint16_t)port) & UHCI_PORT_ENABLE) == 0)
    {
        if (uptime_ms() - t0 > 500)
            return -1;
        cpu_pause();
    }
    *lowspeed = (uhci_r16((uint16_t)port) & UHCI_PORT_LSDA) != 0;
    return 0;
}

/* ---- 同步控制传输引擎 ---- */

static void uhci_td_fill(uhci_td_t *td, uint32_t link_next, int toggle,
                         uint8_t addr, uint8_t ep, uint8_t pid,
                         const void *buf, int len, int lowspeed)
{
    uint32_t maxlen = len == 0 ? UHCI_TD_MAXLEN_MASK : (uint32_t)(len - 1);

    td->link = link_next;
    td->status = UHCI_TD_ACTIVE | UHCI_TD_CERR;
    if (lowspeed)
        td->status |= UHCI_TD_LS;
    td->token = (uint32_t)pid | ((uint32_t)addr << UHCI_TD_DEV_SHIFT) |
                ((uint32_t)(ep & 0x0F) << UHCI_TD_EP_SHIFT) |
                ((uint32_t)(toggle & 1) << 19) |
                ((maxlen & UHCI_TD_MAXLEN_MASK) << UHCI_TD_MAXLEN_SHIFT);
    td->buffer = uhci_phys(buf);
}

/* 控制传输：setup[8] + 可选数据阶段 + 状态阶段。
 * datalen>0 时 data_in 决定 DATA 方向；STATUS 恒为反方向 DATA1。
 * maxpacket 为端点 0 包长（首包固定用 8）。成功返回实际字节数。 */
static int uhci_control(uint8_t addr, int lowspeed, const uint8_t setup[8],
                        void *data, int datalen, int data_in, int maxpacket)
{
    uint8_t *sp = g_scratch;
    uint8_t *dp = g_scratch + 64;
    int ndata;
    int total = 0;
    int i;
    int ntd;
    int toggle;
    uint64_t t0;

    if (datalen < 0 || datalen > 4096 - 64)
        return -1;
    if (maxpacket <= 0)
        maxpacket = 8;
    for (i = 0; i < 8; i++)
        sp[i] = setup[i];
    if (datalen > 0 && !data_in)
    {
        for (i = 0; i < datalen; i++)
            dp[i] = ((const uint8_t *)data)[i];
    }
    /* SETUP TD：DATA0 */
    uhci_td_fill(&g_tds[0], uhci_link(&g_tds[1], 0, 1), 0, addr, 0,
                 UHCI_PID_SETUP, sp, 8, lowspeed);
    /* DATA TDs：DATA1 起交替 */
    ndata = (datalen + maxpacket - 1) / maxpacket;
    if (ndata > UHCI_TD_N - 2)
        return -1; /* 链长超出静态池 */
    toggle = 1;
    for (i = 0; i < ndata; i++)
    {
        int off = i * maxpacket;
        int chunk = datalen - off;

        if (chunk > maxpacket)
            chunk = maxpacket;
        uhci_td_fill(&g_tds[1 + i],
                     uhci_link(&g_tds[1 + i + 1], 0, 1), toggle, addr, 0,
                     data_in ? UHCI_PID_IN : UHCI_PID_OUT, dp + off, chunk,
                     lowspeed);
        toggle ^= 1;
    }
    /* STATUS TD：零长度，反方向，DATA1 */
    uhci_td_fill(&g_tds[1 + ndata], UHCI_PTR_TERM, 1, addr, 0,
                 data_in ? UHCI_PID_OUT : UHCI_PID_IN, dp, 0, lowspeed);
    ntd = 2 + ndata;
    /* 发布：QH 垂直指针指向链首（单次 dword 写，无竞态） */
    g_qh_ctl->element = uhci_link(&g_tds[0], 0, 0);
    /* 轮询最后一个 TD 的 Active 位 */
    t0 = uptime_ms();
    while (g_tds[ntd - 1].status & UHCI_TD_ACTIVE)
    {
        if (!uhci_not_halted())
            return -1;
        if (uptime_ms() - t0 > UHCI_XFER_TIMEOUT_MS)
            return -1;
        cpu_pause();
    }
    /* 查错（NAK 不算错：只是暂无数据） */
    for (i = 0; i < ntd; i++)
    {
        if (g_tds[i].status & UHCI_TD_ERRBITS)
            return -2;
    }
    /* 实际长度：各 DATA TD 的 actlen+1 求和 */
    for (i = 0; i < ndata; i++)
        total += (int)(g_tds[1 + i].status & UHCI_TD_ACTLEN) + 1;
    if (total > datalen)
        total = datalen;
    if (datalen > 0 && data_in)
    {
        for (i = 0; i < total; i++)
            ((uint8_t *)data)[i] = dp[i];
    }
    g_qh_ctl->element = UHCI_PTR_TERM;
    return total;
}

/* ---- USB 标准请求封装 ---- */

static void uhci_setup_pkt(uint8_t *s, uint8_t type, uint8_t req, uint16_t val,
                           uint16_t idx, uint16_t len)
{
    s[0] = type;
    s[1] = req;
    s[2] = (uint8_t)(val & 0xFF);
    s[3] = (uint8_t)(val >> 8);
    s[4] = (uint8_t)(idx & 0xFF);
    s[5] = (uint8_t)(idx >> 8);
    s[6] = (uint8_t)(len & 0xFF);
    s[7] = (uint8_t)(len >> 8);
}

static int uhci_get_desc(uint8_t addr, int lowspeed, uint8_t type,
                         uint8_t idx, uint16_t lang, void *buf, int len,
                         int maxpacket)
{
    uint8_t setup[8];

    uhci_setup_pkt(setup, USB_REQTYPE_IN_STD_DEV, 6,
                   (uint16_t)(((uint16_t)type << 8) | idx), lang,
                   (uint16_t)len);
    return uhci_control(addr, lowspeed, setup, buf, len, 1, maxpacket);
}

static int uhci_set_address(uint8_t addr)
{
    uint8_t setup[8];

    uhci_setup_pkt(setup, USB_REQTYPE_OUT_STD_DEV, 5, addr, 0, 0);
    /* 地址在状态阶段完成后生效：STATUS 走旧地址 0 */
    return uhci_control(0, 0, setup, NULL, 0, 0, 8) < 0 ? -1 : 0;
}

static int uhci_set_configuration(uint8_t addr, int lowspeed, uint8_t cfg)
{
    uint8_t setup[8];

    uhci_setup_pkt(setup, USB_REQTYPE_OUT_STD_DEV, 9, cfg, 0, 0);
    return uhci_control(addr, lowspeed, setup, NULL, 0, 0, 8) < 0 ? -1 : 0;
}

/* HID：切 boot 协议（wValue=0），再 SET_IDLE 免空闲上报 */
static int uhci_set_protocol(uint8_t addr, int lowspeed, uint8_t iface)
{
    uint8_t setup[8];

    uhci_setup_pkt(setup, USB_REQTYPE_OUT_CLASS_IFACE, USB_HID_SET_PROTOCOL,
                   USB_HID_PROTOCOL_BOOT, iface, 0);
    return uhci_control(addr, lowspeed, setup, NULL, 0, 0, 8) < 0 ? -1 : 0;
}

static int uhci_set_idle(uint8_t addr, int lowspeed, uint8_t iface)
{
    uint8_t setup[8];

    uhci_setup_pkt(setup, USB_REQTYPE_OUT_CLASS_IFACE, USB_HID_SET_IDLE, 0,
                   iface, 0);
    return uhci_control(addr, lowspeed, setup, NULL, 0, 0, 8) < 0 ? -1 : 0;
}

/* 在配置描述符块里找 HID boot 键盘接口 + 中断 IN 端点。
 * 成功填回 ep/interval/maxpacket，返回接口号；失败返回 -1。 */
static int uhci_find_kbd_iface(const uint8_t *cfg, int len, uint8_t *ep_out,
                               int *mps_out, int *interval_out)
{
    int off = 0;

    while (off + 2 <= len)
    {
        uint8_t dlen = cfg[off];
        uint8_t dtype = cfg[off + 1];

        if (dlen < 2 || off + dlen > len)
            break;
        if (dtype == USB_DESC_INTERFACE && dlen >= 9 && cfg[off + 5] == 3 &&
            cfg[off + 6] == 1 && cfg[off + 7] == 1)
        {
            /* HID boot keyboard 接口：继续向后找它的端点 */
            int j = off + dlen;

            while (j + 2 <= len)
            {
                uint8_t jl = cfg[j];
                uint8_t jt = cfg[j + 1];

                if (jl < 2 || j + jl > len)
                    break;
                if (jt == USB_DESC_INTERFACE)
                    break; /* 下一个接口：本接口无可用端点 */
                if (jt == USB_DESC_ENDPOINT && jl >= 7 &&
                    (cfg[j + 2] & 0x80) != 0 && (cfg[j + 3] & 3) == 3)
                {
                    *ep_out = cfg[j + 2];
                    *mps_out = cfg[j + 4] | ((int)cfg[j + 5] << 8);
                    *interval_out = cfg[j + 6];
                    return cfg[off + 2]; /* 接口号 */
                }
                j += jl;
            }
            return -1;
        }
        off += dlen;
    }
    return -1;
}

/* 布防中断 IN 端点：TD 常驻骨架 QH，Active=1 等报告 */
static void uhci_int_arm(void)
{
    int chunk = g_int_mps < 8 ? g_int_mps : 8;

    uhci_td_fill(g_td_int, UHCI_PTR_TERM, g_int_toggle, (uint8_t)g_addr,
                 (uint8_t)(g_int_ep & 0x0F), UHCI_PID_IN, g_intbuf, chunk,
                 g_int_low);
    g_qh_int->element = uhci_link(g_td_int, 0, 0);
}

/* 轮询一次：1=收到新报告（8 字节已拷入 out），0=无事，<0=硬错误 */
static int uhci_int_poll(uint8_t out[8])
{
    int i;

    if ((g_td_int->status & UHCI_TD_ACTIVE) != 0)
        return 0;
    if (g_td_int->status & UHCI_TD_ERRBITS)
        return -1;
    for (i = 0; i < 8; i++)
        out[i] = g_intbuf[i];
    g_int_toggle ^= 1;
    uhci_int_arm();
    return 1;
}

/* ---- 控制器发现与初始化 ---- */

static int uhci_pci_probe(const pci_dev_t *d)
{
    /* 匹配已由注册表按 class/subclass 做过；这里只验 prog-if 与 BAR */
    if (d->header != 0 || d->prog_if != 0)
        return -1;
    if (!d->bars[4].present || !d->bars[4].is_io || d->bars[4].addr == 0)
        return -1;
    return 0;
}

static const pci_driver_t uhci_driver = {
    "uhci",
    0xFFFF,
    0xFFFF,
    0x0C,
    0x03,
    uhci_pci_probe,
};

/* DMA 工作区 */
static int uhci_alloc_mem()
{
    uint64_t p;

    p = alloc_page();
    if (p == 0 || p == PMM_INVALID_ADDR)
        return -1;
    g_frames = (uint32_t *)(uintptr_t)p;
    p = alloc_page();
    if (p == 0 || p == PMM_INVALID_ADDR)
        return -1;
    kernel_memset((void *)(uintptr_t)p, 0, 4096);
    g_qh_ctl = (uhci_qh_t *)(uintptr_t)p;
    g_qh_int = (uhci_qh_t *)((uint8_t *)(uintptr_t)p + 16);
    g_tds = (uhci_td_t *)((uint8_t *)(uintptr_t)p + 32);
    g_td_int = (uhci_td_t *)((uint8_t *)(uintptr_t)p + 32 +
                             64 * sizeof(uhci_td_t));
    p = alloc_page();
    if (p == 0 || p == PMM_INVALID_ADDR)
        return -1;
    kernel_memset((void *)(uintptr_t)p, 0, 4096);
    g_scratch = (uint8_t *)(uintptr_t)p;
    p = alloc_page();
    if (p == 0 || p == PMM_INVALID_ADDR)
        return -1;
    kernel_memset((void *)(uintptr_t)p, 0, 4096);
    g_intbuf = (uint8_t *)(uintptr_t)p;
    return 0;
}

static int uhci_init(const pci_dev_t *d)
{
    uint32_t legsup;

    g_iobase = (uint16_t)(d->bars[4].addr & 0xFFF0u);
    if (g_iobase == 0)
        return -1;
    if (uhci_alloc_mem() != 0)
        return -1;
    /* 关 BIOS 遗留 USB 模拟（无 SMI 环境下无害，真实硬件必需） */
    legsup = pci_cfg_read32(d->bus, d->slot, d->func, 0xC0);
    pci_cfg_write32(d->bus, d->slot, d->func, 0xC0, legsup | 0x2000u);
    /* I/O 空间 + 总线主控（DMA 搬运 TD 数据），读回确认 */
    if ((pci_enable(d, (uint16_t)(PCI_CMD_IO_SPACE | PCI_CMD_BUS_MASTER)) &
         (PCI_CMD_IO_SPACE | PCI_CMD_BUS_MASTER)) !=
        (PCI_CMD_IO_SPACE | PCI_CMD_BUS_MASTER))
        return -1;
    if (uhci_reset() != 0)
        return -1;
    if (uhci_start() != 0)
        return -1;
    return 0;
}

/* 内核 USB 任务 */
void usb_bootstrap()
{
    int i;
    const pci_dev_t *uhci = NULL;
    int port = -1;
    int lowspeed = 0;
    usb_desc_device_t devd;
    uint8_t cfg9[9];
    uint8_t cfgfull[256];
    int total;
    uint8_t ep;
    int mps;
    int interval;
    int iface;
    int r;

    log_success("USB", "bootstrap start\n");
    for (i = 0; i < pci_count(); i++)
    {
        const pci_dev_t *d = pci_get(i);

        if (d != NULL && d->class_code == 0x0C && d->subclass == 0x03 &&
            (d->prog_if & 0x7F) == 0)
        {
            uhci = d;
            break;
        }
    }
    if (uhci == NULL)
    {
        log_failure("USB", "no UHCI controller found\n");
        return;
    }
    if (uhci_init(uhci) != 0)
    {
        log_failure("USB", "controller init failed\n");
        return;
    }
    log_success("USB", "UHCI run io=0x%x\n", g_iobase);
    if (pci_register_driver(&uhci_driver) == 0)
    {
        pci_bind_drivers();
        log_success("USB", "driver bound: %s\n",
                    uhci->bound != NULL ? uhci->bound->name : "-");
    }
    /* 找带设备的端口并复位 */
    for (i = 0; i < 2; i++)
    {
        int ls = 0;
        uint16_t reg = (uint16_t)(i == 0 ? UHCI_PORTSC1 : UHCI_PORTSC2);

        if (uhci_port_reset(reg, &ls) == 0)
        {
            port = reg;
            lowspeed = ls;
            break;
        }
    }
    if (port < 0)
    {
        log_success("USB", "no device on root ports\n");
        return;
    }
    log_success("USB", "device on port %d (%s-speed)\n", port == UHCI_PORTSC1 ? 1 : 2,
                lowspeed ? "low" : "full");
    /* 取设备描述符（先 8 字节拿 maxpacket，再取全） */
    kernel_memset(&devd, 0, sizeof(devd));
    r = uhci_get_desc(0, lowspeed, USB_DESC_DEVICE, 0, 0, (uint8_t *)&devd,
                      8, 8);
    if (r < 0)
    {
        log_failure("USB", "GET_DESCRIPTOR(8) failed\n");
        return;
    }
    /* 分配地址 1 */
    if (uhci_set_address(1) != 0)
    {
        log_failure("USB", "SET_ADDRESS failed\n");
        return;
    }
    g_addr = 1;
    msleep(10);
    kernel_memset(&devd, 0, sizeof(devd));
    r = uhci_get_desc(1, lowspeed, USB_DESC_DEVICE, 0, 0, (uint8_t *)&devd,
                      (int)sizeof(devd), devd.max_packet0 != 0 ? devd.max_packet0 : 8);
    if (r < 0)
    {
        log_failure("USB", "GET_DESCRIPTOR(18) failed\n");
        return;
    }
    log_success("USB", "keyboard vid=%04x pid=%04x mps=%u\n", devd.vendor,
                devd.product, devd.max_packet0);
    /* 取配置描述符：先 9 字节拿总长，再取全 */
    kernel_memset(cfg9, 0, sizeof(cfg9));
    r = uhci_get_desc(1, lowspeed, USB_DESC_CONFIG, 0, 0, cfg9, 9,
                      devd.max_packet0);
    if (r < 0)
    {
        log_failure("USB", "GET_DESCRIPTOR(config,9) failed\n");
        return;
    }
    total = cfg9[2] | ((int)cfg9[3] << 8);
    if (total <= 0 || total > (int)sizeof(cfgfull))
    {
        log_failure("USB", "bad config total %d\n", total);
        return;
    }
    kernel_memset(cfgfull, 0, sizeof(cfgfull));
    r = uhci_get_desc(1, lowspeed, USB_DESC_CONFIG, 0, 0, cfgfull, total,
                      devd.max_packet0);
    if (r < 0)
    {
        log_failure("USB", "GET_DESCRIPTOR(config,%d) failed\n", total);
        return;
    }
    iface = uhci_find_kbd_iface(cfgfull, total, &ep, &mps, &interval);
    if (iface < 0)
    {
        log_failure("USB", "no HID boot keyboard interface\n");
        return;
    }
    log_success("USB", "iface=%d ep=0x%x mps=%d interval=%dms\n", iface, ep,
                mps, interval);
    if (uhci_set_configuration(1, lowspeed, 1) != 0)
    {
        log_failure("USB", "SET_CONFIGURATION failed\n");
        return;
    }
    if (uhci_set_protocol(1, lowspeed, (uint8_t)iface) != 0)
    {
        log_failure("USB", "SET_PROTOCOL(boot) failed\n");
        return;
    }
    uhci_set_idle(1, lowspeed, (uint8_t)iface); /* 失败不致命 */
    /* 布防中断端点并轮询上报 */
    g_int_ep = ep;
    g_int_mps = mps;
    g_int_interval = interval;
    g_int_low = lowspeed;
    g_int_toggle = 0;
    uhci_int_arm();
    log_success("USB", "interrupt endpoint armed, polling...\n");
    for (;;)
    {
        uint8_t rep[8];
        int k;

        msleep(10); /* 轮询节拍：复用端点 interval 量级 */
        k = uhci_int_poll(rep);
        if (k > 0)
        {
            hid_kbd_report(rep); /* 翻译 + 注入 /dev/kbd0 队列 */
            continue;
        }
        if (k < 0)
        {
            log_failure("USB", "interrupt transfer error, re-arm\n");
            uhci_int_arm();
        }
    }
}
