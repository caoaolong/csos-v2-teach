#include <kernel/gpu/virtio_gpu.h>
#include <kernel/gpu/display.h>
#include <kernel/config.h>
#include <kernel/kernel.h>
#include <kernel/memory/pmm.h>
#include <kernel/memory/vmm.h>
#include <kernel/gfx/console.h>
#include <kernel/pci.h>
#include <kernel/serial.h>
#include <kernel/string.h>
#include <kernel/cpu.h>
#include <abi.h>

/* ===================== virtio-pci（modern）=====================
 * QEMU 9.x 的 virtio-gpu-pci 默认是 modern-only（设备号 0x1050），
 * 没有 legacy I/O 寄存器组，寄存器位置由 PCI capability 描述。
 */

#define VIRTIO_PCI_VENDOR 0x1AF4
#define VIRTIO_GPU_DEV_LEGACY 0x1010 /* transitional（-device virtio-gpu-pci,disable-legacy=off） */
#define VIRTIO_GPU_DEV_MODERN 0x1050 /* modern-only（默认） */

#define VIRTIO_PCI_CAP_ID 0x09
#define VIRTIO_PCI_CAP_COMMON 1
#define VIRTIO_PCI_CAP_NOTIFY 2
#define VIRTIO_PCI_CAP_ISR 3
#define VIRTIO_PCI_CAP_DEVICE 4
#define VIRTIO_PCI_CAP_PCI_CFG 5 /* 备用窗口访问，驱动用不上 */

/* common cfg 寄存器偏移 */
#define VG_DEV_FEATURE_SEL 0x00 /* u32 */
#define VG_DEV_FEATURE 0x04     /* u32 */
#define VG_DRV_FEATURE_SEL 0x08 /* u32 */
#define VG_DRV_FEATURE 0x0C     /* u32 */
#define VG_DEV_STATUS 0x14      /* u8  */
#define VG_QUEUE_SEL 0x16       /* u16 */
#define VG_QUEUE_SIZE 0x18      /* u16 */
#define VG_QUEUE_ENABLE 0x1C    /* u16 */
#define VG_QUEUE_NOTIFY_OFF 0x1E/* u16 */
#define VG_QUEUE_DESC 0x20      /* u64：描述符表物理地址 */
#define VG_QUEUE_AVAIL 0x28     /* u64：avail 环物理地址 */
#define VG_QUEUE_USED 0x30      /* u64：used 环物理地址 */

/* device_status 位 */
#define VIRTIO_STATUS_ACK 1
#define VIRTIO_STATUS_DRIVER 2
#define VIRTIO_STATUS_DRIVER_OK 4
#define VIRTIO_STATUS_FEATURES_OK 8
#define VIRTIO_STATUS_FAILED 128

#define VIRTIO_F_VERSION_1 32

/* ===================== virtio-gpu 协议 ===================== */

#define VIRTIO_GPU_CMD_GET_DISPLAY_INFO 0x0100
#define VIRTIO_GPU_CMD_RESOURCE_CREATE_2D 0x0101
#define VIRTIO_GPU_CMD_RESOURCE_UNREF 0x0102
#define VIRTIO_GPU_CMD_SET_SCANOUT 0x0103
#define VIRTIO_GPU_CMD_RESOURCE_FLUSH 0x0104
#define VIRTIO_GPU_CMD_TRANSFER_TO_HOST_2D 0x0105
#define VIRTIO_GPU_CMD_RESOURCE_ATTACH_BACKING 0x0106

#define VIRTIO_GPU_RESP_OK_NODATA 0x1100
#define VIRTIO_GPU_RESP_OK_DISPLAY_INFO 0x1101

#define VIRTIO_GPU_FORMAT_B8G8R8A8_UNORM 1

#define VIRTIO_GPU_MAX_SCANOUTS 16

typedef struct vg_ctrl_hdr
{
    uint32_t type;
    uint32_t flags;
    uint64_t fence_id;
    uint32_t ctx_id;
    uint8_t ring_idx;
    uint8_t padding[3];
} __attribute__((packed)) vg_ctrl_hdr_t;

typedef struct vg_rect
{
    uint32_t x;
    uint32_t y;
    uint32_t width;
    uint32_t height;
} __attribute__((packed)) vg_rect_t;

typedef struct vg_display_one
{
    uint32_t x;
    uint32_t y;
    uint32_t width;
    uint32_t height;
    uint32_t enabled;
    uint32_t flags;
} __attribute__((packed)) vg_display_one_t;

typedef struct vg_display_info
{
    vg_ctrl_hdr_t hdr;
    vg_display_one_t pmodes[VIRTIO_GPU_MAX_SCANOUTS];
} __attribute__((packed)) vg_display_info_t;

typedef struct vg_create_2d
{
    vg_ctrl_hdr_t hdr;
    uint32_t resource_id;
    uint32_t format;
    uint32_t width;
    uint32_t height;
} __attribute__((packed)) vg_create_2d_t;

typedef struct vg_backing_entry
{
    uint64_t addr;
    uint32_t length;
    uint32_t padding;
} __attribute__((packed)) vg_backing_entry_t;

typedef struct vg_attach_backing
{
    vg_ctrl_hdr_t hdr;
    uint32_t resource_id;
    uint32_t nr_entries;
    vg_backing_entry_t entries[1];
} __attribute__((packed)) vg_attach_backing_t;

typedef struct vg_set_scanout
{
    vg_ctrl_hdr_t hdr;
    vg_rect_t r;
    uint32_t scanout_id;
    uint32_t resource_id;
} __attribute__((packed)) vg_set_scanout_t;

typedef struct vg_transfer_2d
{
    vg_ctrl_hdr_t hdr;
    vg_rect_t r;
    uint64_t offset;
    uint32_t resource_id;
    uint32_t padding;
} __attribute__((packed)) vg_transfer_2d_t;

typedef struct vg_resource_flush
{
    vg_ctrl_hdr_t hdr;
    vg_rect_t r;
    uint32_t resource_id;
    uint32_t padding;
} __attribute__((packed)) vg_resource_flush_t;

typedef struct vg_resource_unref
{
    vg_ctrl_hdr_t hdr;
    uint32_t resource_id;
    uint32_t padding;
} __attribute__((packed)) vg_resource_unref_t;

/* ===================== 分离式 virtqueue ===================== */

#define VQ_DESC_NEXT 1
#define VQ_DESC_WRITE 2

typedef struct vq_desc
{
    uint64_t addr;
    uint32_t len;
    uint16_t flags;
    uint16_t next;
} vq_desc_t;

typedef struct vq_used_elem
{
    uint32_t id;
    uint32_t len;
} vq_used_elem_t;

/* avail/used 环长度随队列大小变化，这里只声明首元素，实际按基址+偏移访问 */
typedef struct vq_avail
{
    uint16_t flags;
    uint16_t idx;
    uint16_t ring[1];
} vq_avail_t;

typedef struct vq_used
{
    uint16_t flags;
    uint16_t idx;
    vq_used_elem_t ring[1];
} vq_used_t;

/* ===================== 驱动状态 ===================== */

static volatile uint8_t *g_common;
static volatile uint8_t *g_notify;
static volatile uint8_t *g_isr;
static volatile uint8_t *g_devcfg;
static volatile uint16_t *g_notify_addr; /* notify 基址 + queue_notify_off*mult */
static uint32_t g_notify_mult;

static uint64_t g_ring_pa; /* 队列内存（identity：物理即虚拟） */
static vq_desc_t *g_desc;
static vq_avail_t *g_avail;
static vq_used_t *g_used;
static uint16_t g_qsz;
static uint16_t g_used_idx;

static uint64_t g_dma_pa; /* 一页命令 + 一页响应 */
static uint64_t g_cmd_pa;
static uint64_t g_resp_pa;

static uint32_t g_width;
static uint32_t g_height;
static uint64_t g_fb_pa; /* 线性后备缓冲（也是 boot_info 的 framebuffer_base） */
static uint64_t g_fb_pages;
static struct boot_info *g_boot; /* reserve 记下，start 里可按宿主 pmode 修正 */
static int g_reserved;
static int g_ready;
static int g_dead;  /* 命令超时过：不再提交，避免每帧刷错误日志 */
static int g_busy;  /* 单命令缓冲：重入直接跳过 */

static uint32_t g_resource_id = 1;
static uint32_t g_scanout_id = 0;

/* ===================== 寄存器访问 ===================== */

static inline uint8_t vg_r8(uint32_t off) { return *(volatile uint8_t *)(g_common + off); }
static inline uint16_t vg_r16(uint32_t off) { return *(volatile uint16_t *)(g_common + off); }
static inline uint32_t vg_r32(uint32_t off) { return *(volatile uint32_t *)(g_common + off); }
static inline uint64_t vg_r64(uint32_t off) { return *(volatile uint64_t *)(g_common + off); }
static inline void vg_w8(uint32_t off, uint8_t v) { *(volatile uint8_t *)(g_common + off) = v; }
static inline void vg_w16(uint32_t off, uint16_t v) { *(volatile uint16_t *)(g_common + off) = v; }
static inline void vg_w32(uint32_t off, uint32_t v) { *(volatile uint32_t *)(g_common + off) = v; }
static inline void vg_w64(uint32_t off, uint64_t v) { *(volatile uint64_t *)(g_common + off) = v; }

static void mem_fence(void)
{
    __asm__ volatile("mfence" ::: "memory");
}

static void pause_cpu(void)
{
    __asm__ volatile("pause");
}

/* ===================== PCI 发现 ===================== */

static int vgpu_pci_probe(const pci_dev_t *d)
{
    int i;
    int mmio = 0;

    if (d->vendor != VIRTIO_PCI_VENDOR)
        return -1;
    if (d->device != VIRTIO_GPU_DEV_MODERN && d->device != VIRTIO_GPU_DEV_LEGACY)
        return -1;
    if (d->header != 0)
        return -1;
    /* modern 寄存器组必须在 MMIO BAR 里 */
    for (i = 0; i < 6; i++)
        if (d->bars[i].present && !d->bars[i].is_io)
            mmio = 1;
    return mmio ? 0 : -1;
}

static const pci_driver_t vgpu_driver = {
    "virtio-gpu",
    VIRTIO_PCI_VENDOR,
    0xFFFF,
    0xFF,
    0xFF,
    vgpu_pci_probe,
};

/* 把 BAR 区间按恒等地址映射成 MMIO（物理地址在 identity map 覆盖范围之外时必需） */
static int vg_map_bar(const pci_dev_t *d, uint8_t idx)
{
    uint64_t pa;
    uint64_t end;

    if (idx >= 6 || !d->bars[idx].present || d->bars[idx].is_io ||
        d->bars[idx].size == 0 || d->bars[idx].addr == 0)
        return -1;
    pa = d->bars[idx].addr & ~(PAGE_SIZE - 1);
    end = (d->bars[idx].addr + d->bars[idx].size + PAGE_SIZE - 1) &
          ~(PAGE_SIZE - 1);
    for (; pa < end; pa += PAGE_SIZE)
    {
        if (map_page(pa, pa, PTE_PRESENT | PTE_WRITABLE | PTE_WRITE_THROUGH) != 0)
            return -1;
    }
    return 0;
}

/* 走 PCI capability 链找 common/notify/isr/device 四组寄存器 */
static int vg_find_caps(const pci_dev_t *d)
{
    uint8_t cap;
    uint8_t mapped = 0;
    int i;

    if (!(pci_cfg_read16(d->bus, d->slot, d->func, 0x06) & 0x10))
        return -1; /* 没有 capability 链 */

    cap = (uint8_t)(pci_cfg_read8(d->bus, d->slot, d->func, 0x34) & ~3u);
    for (i = 0; i < 64 && cap != 0; i++)
    {
        uint8_t id = pci_cfg_read8(d->bus, d->slot, d->func, cap);
        uint8_t next = pci_cfg_read8(d->bus, d->slot, d->func, (uint8_t)(cap + 1));

        if (id == VIRTIO_PCI_CAP_ID)
        {
            uint8_t type = pci_cfg_read8(d->bus, d->slot, d->func, (uint8_t)(cap + 3));
            uint8_t bar = pci_cfg_read8(d->bus, d->slot, d->func, (uint8_t)(cap + 4));
            uint32_t off = pci_cfg_read32(d->bus, d->slot, d->func, (uint8_t)(cap + 8));
            uint64_t base;

            /* PCI_CFG（type 5）是“经 BAR 窗口访问配置空间”的备用通道，
             * MMIO 直访用不上；BAR 缺失的 cap 同样跳过，不判死整个探测 */
            if (type == VIRTIO_PCI_CAP_PCI_CFG || bar >= 6 ||
                !d->bars[bar].present || d->bars[bar].is_io ||
                d->bars[bar].size == 0)
            {
                cap = next;
                continue;
            }
            if (!(mapped & (1u << bar)))
            {
                if (vg_map_bar(d, bar) != 0)
                    return -1;
                mapped |= (uint8_t)(1u << bar);
            }
            base = d->bars[bar].addr + off;
            if (type == VIRTIO_PCI_CAP_COMMON)
                g_common = (volatile uint8_t *)(uintptr_t)base;
            else if (type == VIRTIO_PCI_CAP_NOTIFY)
            {
                g_notify = (volatile uint8_t *)(uintptr_t)base;
                g_notify_mult = pci_cfg_read32(d->bus, d->slot, d->func,
                                               (uint8_t)(cap + 16));
            }
            else if (type == VIRTIO_PCI_CAP_ISR)
                g_isr = (volatile uint8_t *)(uintptr_t)base;
            else if (type == VIRTIO_PCI_CAP_DEVICE)
                g_devcfg = (volatile uint8_t *)(uintptr_t)base;
        }
        cap = next;
    }
    return (g_common != NULL && g_notify != NULL) ? 0 : -1;
}

/* ===================== 设备握手与队列 ===================== */

static void vg_set_status(uint8_t s)
{
    vg_w8(VG_DEV_STATUS, s);
}

static int vg_handshake(void)
{
    uint32_t feat_lo;
    uint32_t feat_hi;
    unsigned long spins;

    /* OVMF 的 VirtioGpuDxe 已经驱动过这块卡：先复位再重新握手 */
    vg_set_status(0);
    for (spins = 0; spins < 1000000ul; spins++)
    {
        if (vg_r8(VG_DEV_STATUS) == 0)
            break;
        pause_cpu();
    }
    vg_set_status(VIRTIO_STATUS_ACK);
    vg_set_status(VIRTIO_STATUS_ACK | VIRTIO_STATUS_DRIVER);

    vg_w32(VG_DEV_FEATURE_SEL, 0);
    feat_lo = vg_r32(VG_DEV_FEATURE);
    vg_w32(VG_DEV_FEATURE_SEL, 1);
    feat_hi = vg_r32(VG_DEV_FEATURE);
    log_success("VIRTIO", "features %08x:%08x\n", feat_hi, feat_lo);

    if (!(feat_hi & (1u << (VIRTIO_F_VERSION_1 - 32))))
    {
        log_failure("VIRTIO", "device lacks VERSION_1 (legacy-only, unsupported)\n");
        return -1;
    }

    /* 只接受 VERSION_1；其它特性（virgl/blob/context）一律不开 */
    vg_w32(VG_DRV_FEATURE_SEL, 0);
    vg_w32(VG_DRV_FEATURE, 0);
    vg_w32(VG_DRV_FEATURE_SEL, 1);
    vg_w32(VG_DRV_FEATURE, 1u << (VIRTIO_F_VERSION_1 - 32));

    vg_set_status(VIRTIO_STATUS_ACK | VIRTIO_STATUS_DRIVER |
                  VIRTIO_STATUS_FEATURES_OK);
    if (!(vg_r8(VG_DEV_STATUS) & VIRTIO_STATUS_FEATURES_OK))
    {
        log_failure("VIRTIO", "FEATURES_OK rejected\n");
        vg_set_status(VIRTIO_STATUS_FAILED);
        return -1;
    }
    return 0;
}

static int vg_queue_init(void)
{
    uint64_t desc_off;
    uint64_t avail_off;
    uint64_t used_off;
    uint64_t bytes;
    uint64_t pages;
    uint16_t notify_off;

    vg_w16(VG_QUEUE_SEL, 0); /* 控制队列固定是 0 */
    g_qsz = vg_r16(VG_QUEUE_SIZE);
    if (g_qsz == 0 || g_qsz > 1024)
    {
        log_failure("VIRTIO", "bad controlq size %u\n", g_qsz);
        return -1;
    }

    /* 布局：desc | avail | 4K 对齐 | used */
    desc_off = 0;
    avail_off = (uint64_t)g_qsz * sizeof(vq_desc_t);
    used_off = (avail_off + sizeof(vq_avail_t) + 2 * (uint64_t)g_qsz + PAGE_SIZE - 1) &
               ~(PAGE_SIZE - 1);
    bytes = used_off + sizeof(vq_used_t) + 8 * (uint64_t)g_qsz;
    pages = (bytes + PAGE_SIZE - 1) / PAGE_SIZE;

    g_ring_pa = alloc_pages(pages);
    if (g_ring_pa == 0 || g_ring_pa == PMM_INVALID_ADDR)
    {
        log_failure("VIRTIO", "alloc ring (%llu pages) failed\n",
                    (unsigned long long)pages);
        return -1;
    }
    kernel_memset((void *)(uintptr_t)g_ring_pa, 0, (uint32_t)(pages * PAGE_SIZE));

    g_desc = (vq_desc_t *)(uintptr_t)(g_ring_pa + desc_off);
    g_avail = (vq_avail_t *)(uintptr_t)(g_ring_pa + avail_off);
    g_used = (vq_used_t *)(uintptr_t)(g_ring_pa + used_off);
    g_used_idx = 0;

    vg_w64(VG_QUEUE_DESC, g_ring_pa + desc_off);
    vg_w64(VG_QUEUE_AVAIL, g_ring_pa + avail_off);
    vg_w64(VG_QUEUE_USED, g_ring_pa + used_off);
    vg_w16(VG_QUEUE_ENABLE, 1);

    notify_off = vg_r16(VG_QUEUE_NOTIFY_OFF);
    g_notify_addr =
        (volatile uint16_t *)(g_notify + (uint64_t)notify_off * g_notify_mult);

    log_success("VIRTIO", "controlq size=%u ring=0x%llx notify_off=%u\n", g_qsz,
                (unsigned long long)g_ring_pa, notify_off);
    return 0;
}

/* ===================== 命令提交 ===================== */

/* 单命令在飞：desc[0]=请求（只读），desc[1]=响应（设备写）。
 * 返回 0 表示设备回了 OK；resp_type 通过参数带回。 */
static int vg_exec(uint32_t cmd_len, uint32_t cmd_type)
{
    uint16_t slot;
    unsigned long spins;
    vg_ctrl_hdr_t *resp = (vg_ctrl_hdr_t *)(uintptr_t)g_resp_pa;

    if (!g_ready || g_busy || g_dead)
        return -1;
    g_busy = 1;

    kernel_memset((void *)(uintptr_t)g_resp_pa, 0, 64);

    g_desc[0].addr = g_cmd_pa;
    g_desc[0].len = cmd_len;
    g_desc[0].flags = VQ_DESC_NEXT;
    g_desc[0].next = 1;
    g_desc[1].addr = g_resp_pa;
    g_desc[1].len = (uint32_t)PAGE_SIZE;
    g_desc[1].flags = VQ_DESC_WRITE;
    g_desc[1].next = 0;

    slot = (uint16_t)(g_avail->idx % g_qsz);
    g_avail->ring[slot] = 0; /* 链头恒为 desc[0] */
    mem_fence();
    g_avail->idx = (uint16_t)(g_avail->idx + 1);
    mem_fence();
    *g_notify_addr = 0; /* notify 地址本身编码队列号，指针处写入“队列 0” */

    for (spins = 0; spins < 20000000ul; spins++)
    {
        if (g_used->idx != g_used_idx)
            break;
        pause_cpu();
    }
    if (g_used->idx == g_used_idx)
    {
        g_busy = 0;
        g_dead = 1;
        log_failure("VIRTIO", "cmd 0x%x timeout, flush disabled\n", cmd_type);
        return -1;
    }
    g_used_idx = g_used->idx; /* 只有一条在飞，跳过可能插入的事件项 */
    if (g_isr != NULL)
        (void)*(volatile uint8_t *)g_isr; /* 读 ISR 清中断状态 */

    g_busy = 0;
    if (resp->type != VIRTIO_GPU_RESP_OK_NODATA &&
        resp->type != VIRTIO_GPU_RESP_OK_DISPLAY_INFO)
    {
        log_failure("VIRTIO", "cmd 0x%x -> resp 0x%x\n", cmd_type,
                    resp->type);
        return -1;
    }
    return 0;
}

static vg_ctrl_hdr_t *vg_cmd_hdr(uint32_t type)
{
    vg_ctrl_hdr_t *h = (vg_ctrl_hdr_t *)(uintptr_t)g_cmd_pa;

    kernel_memset(h, 0, 64);
    h->type = type;
    return h;
}

static int vg_get_display_info(uint32_t *pmode_w, uint32_t *pmode_h)
{
    vg_display_info_t *info;
    int i;

    vg_cmd_hdr(VIRTIO_GPU_CMD_GET_DISPLAY_INFO);
    if (vg_exec(sizeof(vg_ctrl_hdr_t), VIRTIO_GPU_CMD_GET_DISPLAY_INFO) != 0)
        return -1;
    info = (vg_display_info_t *)(uintptr_t)g_resp_pa;
    for (i = 0; i < VIRTIO_GPU_MAX_SCANOUTS; i++)
    {
        if (!info->pmodes[i].enabled)
            continue;
        log_success("VIRTIO", "scanout %d: %ux%u+%u+%u\n", i,
                    info->pmodes[i].width, info->pmodes[i].height,
                    info->pmodes[i].x, info->pmodes[i].y);
        /* 首个可用 scanout 即宿主窗口尺寸，带回给调用方 */
        if (pmode_w != NULL && pmode_h != NULL &&
            *pmode_w == 0 && info->pmodes[i].width != 0)
        {
            *pmode_w = info->pmodes[i].width;
            *pmode_h = info->pmodes[i].height;
        }
    }
    return 0;
}

static int vg_create_2d(uint32_t id, uint32_t fmt, uint32_t w, uint32_t h)
{
    vg_create_2d_t *c = (vg_create_2d_t *)(uintptr_t)g_cmd_pa;

    vg_cmd_hdr(VIRTIO_GPU_CMD_RESOURCE_CREATE_2D);
    c->resource_id = id;
    c->format = fmt;
    c->width = w;
    c->height = h;
    return vg_exec(sizeof(vg_create_2d_t), VIRTIO_GPU_CMD_RESOURCE_CREATE_2D);
}

static int vg_attach_backing(uint32_t id, uint64_t addr, uint32_t len)
{
    vg_attach_backing_t *a = (vg_attach_backing_t *)(uintptr_t)g_cmd_pa;

    vg_cmd_hdr(VIRTIO_GPU_CMD_RESOURCE_ATTACH_BACKING);
    a->resource_id = id;
    a->nr_entries = 1;
    a->entries[0].addr = addr;
    a->entries[0].length = len;
    a->entries[0].padding = 0;
    return vg_exec((uint32_t)(sizeof(vg_attach_backing_t)),
                   VIRTIO_GPU_CMD_RESOURCE_ATTACH_BACKING);
}

static int vg_set_scanout(uint32_t scanout, uint32_t id, uint32_t w, uint32_t h)
{
    vg_set_scanout_t *s = (vg_set_scanout_t *)(uintptr_t)g_cmd_pa;

    vg_cmd_hdr(VIRTIO_GPU_CMD_SET_SCANOUT);
    s->r.x = 0;
    s->r.y = 0;
    s->r.width = w;
    s->r.height = h;
    s->scanout_id = scanout;
    s->resource_id = id;
    return vg_exec(sizeof(vg_set_scanout_t), VIRTIO_GPU_CMD_SET_SCANOUT);
}

static int vg_unref(uint32_t id)
{
    vg_resource_unref_t *u = (vg_resource_unref_t *)(uintptr_t)g_cmd_pa;

    vg_cmd_hdr(VIRTIO_GPU_CMD_RESOURCE_UNREF);
    u->resource_id = id;
    u->padding = 0;
    return vg_exec(sizeof(vg_resource_unref_t),
                   VIRTIO_GPU_CMD_RESOURCE_UNREF);
}

static void vg_transfer(uint32_t id, uint32_t x, uint32_t y, uint32_t w,
                        uint32_t h)
{
    vg_transfer_2d_t *t = (vg_transfer_2d_t *)(uintptr_t)g_cmd_pa;

    vg_cmd_hdr(VIRTIO_GPU_CMD_TRANSFER_TO_HOST_2D);
    t->r.x = x;
    t->r.y = y;
    t->r.width = w;
    t->r.height = h;
    t->offset = 0;
    t->resource_id = id;
    t->padding = 0;
    (void)vg_exec(sizeof(vg_transfer_2d_t), VIRTIO_GPU_CMD_TRANSFER_TO_HOST_2D);
}

static void vg_flush_res(uint32_t id, uint32_t x, uint32_t y, uint32_t w,
                         uint32_t h)
{
    vg_resource_flush_t *f = (vg_resource_flush_t *)(uintptr_t)g_cmd_pa;

    vg_cmd_hdr(VIRTIO_GPU_CMD_RESOURCE_FLUSH);
    f->r.x = x;
    f->r.y = y;
    f->r.width = w;
    f->r.height = h;
    f->resource_id = id;
    f->padding = 0;
    (void)vg_exec(sizeof(vg_resource_flush_t), VIRTIO_GPU_CMD_RESOURCE_FLUSH);
}

/* ===================== 对外接口 ===================== */

/* 候选分辨率：配置优先，其后按面积降档（分配失败时逐档退）。
 * csos.cfg 未写 resolution=（auto）时，start 阶段会再用宿主 pmode
 * （QEMU 当前窗口尺寸）修正本函数选的档，见 vg_follow_host_pmode。 */
static const uint16_t g_fallback_modes[][2] = {
    {1280, 720},
    {1024, 768},
    {800, 600},
};

int virtio_gpu_reserve(struct boot_info *boot)
{
    const pci_dev_t *dev = NULL;
    uint16_t cand[4][2];
    int ncand = 0;
    int i;

    if (boot == NULL)
        return -1;
    if (boot->framebuffer_base != 0)
        return -1; /* 已有可用显存（GOP 或 bochs）：不抢 */

    if (pci_register_driver(&vgpu_driver) == 0)
        pci_bind_drivers();
    for (i = 0; i < pci_count(); i++)
    {
        const pci_dev_t *d = pci_get(i);

        if (d != NULL && d->bound == &vgpu_driver)
        {
            dev = d;
            break;
        }
    }
    if (dev == NULL)
        return -1;

    if (g_boot_config.disp_w != 0 && g_boot_config.disp_h != 0)
    {
        cand[ncand][0] = (uint16_t)g_boot_config.disp_w;
        cand[ncand][1] = (uint16_t)g_boot_config.disp_h;
        ncand++;
    }
    for (i = 0; i < (int)(sizeof(g_fallback_modes) / sizeof(g_fallback_modes[0])); i++)
    {
        if (ncand > 0 && cand[0][0] == g_fallback_modes[i][0] &&
            cand[0][1] == g_fallback_modes[i][1])
            continue;
        cand[ncand][0] = g_fallback_modes[i][0];
        cand[ncand][1] = g_fallback_modes[i][1];
        ncand++;
    }

    for (i = 0; i < ncand; i++)
    {
        uint32_t w = cand[i][0];
        uint32_t h = cand[i][1];
        uint64_t bytes = (uint64_t)w * h * 4ULL;
        uint64_t pages = (bytes + PAGE_SIZE - 1) / PAGE_SIZE;
        uint64_t pa = alloc_pages(pages);

        if (pa == 0 || pa == PMM_INVALID_ADDR)
            continue;
        kernel_memset((void *)(uintptr_t)pa, 0, (uint32_t)bytes);
        g_fb_pa = pa;
        g_fb_pages = pages;
        g_width = w;
        g_height = h;
        g_reserved = 1;
        g_boot = boot;
        boot->framebuffer_base = pa;
        boot->framebuffer_width = w;
        boot->framebuffer_height = h;
        boot->framebuffer_pixels_per_scanline = w;
        boot->framebuffer_pixel_format = 1; /* BGRX：与 B8G8R8A8_UNORM 一致 */
        log_success("VIRTIO", "reserve %ux%u backing=0x%llx (%llu pages)\n", w,
                    h, (unsigned long long)pa, (unsigned long long)pages);
        return 0;
    }

    log_failure("VIRTIO", "no room for scanout backing\n");
    return -1;
}

/* auto 分辨率（csos.cfg 未写 resolution=）时跟随宿主窗口：
 * GET_DISPLAY_INFO 的 pmode 就是 QEMU 当前窗口尺寸。后备缓冲与
 * scanout 按它重定尺寸，窗口与画面 1:1，避免固定 1280x720 被缩放。
 * 显式 resolution= 尊重配置不跟随；重分配失败保持原档。 */
static void vg_follow_host_pmode(void)
{
    uint32_t pw = 0;
    uint32_t ph = 0;
    uint64_t bytes;
    uint64_t pages;
    uint64_t pa;

    if (g_boot_config.disp_w != 0 && g_boot_config.disp_h != 0)
        return; /* 显式配置优先 */
    if (vg_get_display_info(&pw, &ph) != 0 || pw == 0)
        return;
    if (pw == g_width && ph == g_height)
        return;
    if (pw < 640 || ph < 480 || pw > 4096 || ph > 4096)
        return; /* 异常 pmode：保持现有档 */

    bytes = (uint64_t)pw * ph * 4ULL;
    pages = (bytes + PAGE_SIZE - 1) / PAGE_SIZE;
    pa = alloc_pages(pages);
    if (pa == 0 || pa == PMM_INVALID_ADDR)
    {
        log_failure("VIRTIO", "pmode %ux%u alloc failed, keep %ux%u\n",
                    pw, ph, g_width, g_height);
        return;
    }
    kernel_memset((void *)(uintptr_t)pa, 0, (uint32_t)bytes);
    free_pages(g_fb_pa, g_fb_pages);
    g_fb_pa = pa;
    g_fb_pages = pages;
    g_width = pw;
    g_height = ph;
    if (g_boot != NULL)
    {
        g_boot->framebuffer_base = pa;
        g_boot->framebuffer_width = pw;
        g_boot->framebuffer_height = ph;
        g_boot->framebuffer_pixels_per_scanline = pw;
        /* init_vmm 已按旧档缓存显存描述：重缓存重映射，
         * 否则 fb0/fbmap 仍指向已释放的旧缓冲 */
        vmm_framebuffer_update(g_boot);
    }
    log_success("VIRTIO", "follow host pmode %ux%u backing=0x%llx\n", pw, ph,
                (unsigned long long)pa);
}

void virtio_gpu_start(void)
{
    const pci_dev_t *dev = NULL;
    int i;

    if (!g_reserved)
        return;
    for (i = 0; i < pci_count(); i++)
    {
        const pci_dev_t *d = pci_get(i);

        if (d != NULL && d->bound == &vgpu_driver)
        {
            dev = d;
            break;
        }
    }
    if (dev == NULL)
        return;
    log_success("VIRTIO", "bound %04x:%04x (drv %s)\n", dev->vendor,
                dev->device, dev->bound != NULL ? dev->bound->name : "-");

    if (vg_find_caps(dev) != 0)
    {
        log_failure("VIRTIO", "virtio-pci caps not found\n");
        return;
    }
    if (vg_handshake() != 0)
        return;
    if (vg_queue_init() != 0)
        return;

    if (g_devcfg != NULL)
        log_success("VIRTIO", "num_scanouts=%u\n",
                    *(volatile uint32_t *)(g_devcfg + 8));

    g_dma_pa = alloc_pages(2);
    if (g_dma_pa == 0 || g_dma_pa == PMM_INVALID_ADDR)
    {
        log_failure("VIRTIO", "no DMA page\n");
        return;
    }
    g_cmd_pa = g_dma_pa;
    g_resp_pa = g_dma_pa + PAGE_SIZE;
    kernel_memset((void *)(uintptr_t)g_dma_pa, 0, (uint32_t)(2 * PAGE_SIZE));

    /* 队列和缓冲都就绪后再放开 DRIVER_OK */
    vg_set_status(VIRTIO_STATUS_ACK | VIRTIO_STATUS_DRIVER |
                  VIRTIO_STATUS_FEATURES_OK | VIRTIO_STATUS_DRIVER_OK);
    if (vg_r8(VG_DEV_STATUS) & VIRTIO_STATUS_FAILED)
    {
        log_failure("VIRTIO", "device reports FAILED\n");
        return;
    }

    /* 从这里起可以提交命令 */
    g_ready = 1;

    /* auto 分辨率时先看宿主窗口（pmode），再按最终尺寸建资源挂 scanout */
    vg_follow_host_pmode();
    if (vg_create_2d(g_resource_id, VIRTIO_GPU_FORMAT_B8G8R8A8_UNORM, g_width,
                     g_height) != 0)
    {
        g_ready = 0;
        log_failure("VIRTIO", "resource create failed\n");
        return;
    }
    if (vg_attach_backing(g_resource_id, g_fb_pa, g_width * g_height * 4) != 0)
    {
        g_ready = 0;
        log_failure("VIRTIO", "attach backing failed\n");
        return;
    }
    if (vg_set_scanout(g_scanout_id, g_resource_id, g_width, g_height) != 0)
    {
        g_ready = 0;
        log_failure("VIRTIO", "set scanout failed\n");
        return;
    }

    display_set_ops(NULL, virtio_gpu_flush);
    virtio_gpu_flush(); /* 先把清零后的整帧推上去 */
    log_success("VIRTIO", "scanout 0 <- resource %u, %ux%u ready\n",
                g_resource_id, g_width, g_height);
}

void virtio_gpu_flush(void)
{
    if (!g_ready || g_busy || g_dead)
        return;
    vg_transfer(g_resource_id, 0, 0, g_width, g_height);
    vg_flush_res(g_resource_id, 0, 0, g_width, g_height);
}

/* 运行时切换分辨率：建新资源 → 挂新后备 → 切 scanout → 刷一帧 →
 * 更新 vmm/console 描述 → 释放旧资源。任一步失败回滚旧 scanout，
 * 屏幕最多闪一下黑帧，不断流。关中断执行：timer 的 flush 读
 * g_resource_id/宽高，半更新状态会被它撞见。 */
int virtio_gpu_set_mode(uint32_t w, uint32_t h)
{
    uint64_t bytes;
    uint64_t pages;
    uint64_t pa;
    uint64_t irq;
    uint32_t nid;
    uint32_t oid;
    uint32_t ow;
    uint32_t oh;
    int rc = 0;

    if (!g_ready)
        return -ENODEV;
    if (w < 640 || w > 4096 || h < 480 || h > 4096)
        return -EINVAL;
    if (w == g_width && h == g_height)
        return 0;
    bytes = (uint64_t)w * h * 4ULL;
    pages = (bytes + PAGE_SIZE - 1) / PAGE_SIZE;
    pa = alloc_pages(pages);
    if (pa == 0 || pa == PMM_INVALID_ADDR)
        return -ENOMEM;
    kernel_memset((void *)(uintptr_t)pa, 0, (uint32_t)bytes);

    irq = irq_save();
    nid = g_resource_id + 1;
    if (nid == 0)
        nid = 2; /* 0 留空，防回绕撞旧 id */
    ow = g_width;
    oh = g_height;
    if (vg_create_2d(nid, VIRTIO_GPU_FORMAT_B8G8R8A8_UNORM, w, h) != 0)
    {
        rc = -EIO;
        goto out_free;
    }
    if (vg_attach_backing(nid, pa, (uint32_t)(w * (uint64_t)h * 4ULL)) != 0)
    {
        vg_unref(nid);
        rc = -EIO;
        goto out_free;
    }
    if (vg_set_scanout(g_scanout_id, nid, w, h) != 0)
    {
        vg_unref(nid);
        rc = -EIO;
        goto out_free;
    }
    /* 切成功：换全局 → 推黑帧占位（compositor 轮询到新尺寸即重画）→
     * 更新描述 → 释旧资源 */
    oid = g_resource_id;
    g_resource_id = nid;
    g_width = w;
    g_height = h;
    virtio_gpu_flush();
    if (vmm_framebuffer_resize(pa, w, h) != 0)
    {
        /* 描述更新失败是致命不一致：尽量恢复旧 scanout（旧尺寸） */
        vg_set_scanout(g_scanout_id, oid, ow, oh);
        g_resource_id = oid;
        g_width = ow;
        g_height = oh;
        vg_unref(nid);
        rc = -EIO;
        goto out_free;
    }
    fb_console_resize(pa, w, w, h);
    {
        uint64_t old_pa = g_fb_pa;
        uint64_t old_pages = g_fb_pages;

        g_fb_pa = pa;
        g_fb_pages = pages;
        vg_unref(oid);
        free_pages(old_pa, old_pages);
    }
    log_success("VIRTIO", "mode %ux%u backing=0x%llx\n", w, h,
                (unsigned long long)pa);
    irq_restore(irq);
    return 0;

out_free:
    free_pages(pa, pages);
    irq_restore(irq);
    return rc;
}
