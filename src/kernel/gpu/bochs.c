#include <kernel/gpu/bochs.h>
#include <kernel/gpu/display.h>
#include <kernel/kernel.h>
#include <kernel/serial.h>
#include <kernel/pci.h>
#include <kernel/config.h>
#include <kernel/memory/pmm.h>
#include <kernel/memory/vmm.h>
#include <kernel/gfx/console.h>
#include <abi.h>

/* Bochs VBE dispi 端口与寄存器（QEMU -vga std 实现该接口） */
#define BOCHS_INDEX 0x1CE
#define BOCHS_DATA 0x1CF

#define BOCHS_ID 0
#define BOCHS_XRES 1
#define BOCHS_YRES 2
#define BOCHS_BPP 3
#define BOCHS_ENABLE 4
#define BOCHS_VIRT_W 6
#define BOCHS_VIRT_H 7
#define BOCHS_X_OFF 8
#define BOCHS_Y_OFF 9

#define BOCHS_EN_ENABLED 0x01
#define BOCHS_EN_LFB 0x40

/* VGA 状态口：bit3=1 表示正处垂直回扫（消隐期），此时搬运不撕裂 */
#define BOCHS_VGA_STATUS 0x3DA
#define BOCHS_VGA_VRETRACE (1u << 3)

/* 运行时 modeset 缓存：boot_info 是 UEFI 一次性内存，modeset 时填好 */
static uint64_t g_lfb;
static uint64_t g_vram;
static int g_bochs_ready;

void bochs_wait_vblank(void)
{
    unsigned long spins;

    /* 先等出回扫（若正好落在消隐期，跳过本轮，避免等一整帧） */
    spins = 0;
    while ((inb(BOCHS_VGA_STATUS) & BOCHS_VGA_VRETRACE) != 0)
    {
        if (++spins > 1000000ul)
            return; /* 状态位不动（非标准实现）：直接返回，不卡死 */
    }
    /* 再等进入下一次回扫：present 紧随其后，正好落在消隐期开头 */
    spins = 0;
    while ((inb(BOCHS_VGA_STATUS) & BOCHS_VGA_VRETRACE) == 0)
    {
        if (++spins > 1000000ul)
            return;
    }
}

/* 候选分辨率（由高到低）：按显存 BAR0 实际大小取第一个装得下的 */
static const uint16_t g_modes[][2] = {
    {1920, 1080},
    {1600, 900},
    {1280, 1024},
    {1024, 768},
};

/* 精确匹配 Bochs VGA（对比 uhci 的 class 通配：显卡按厂商+设备认领） */
static int bochs_pci_probe(const pci_dev_t *d)
{
    /* 注册表已按 vendor/device 精确过滤；这里只验 BAR0 可用 */
    if (!d->bars[0].present || d->bars[0].is_io || d->bars[0].addr == 0)
        return -1;
    return 0;
}

static const pci_driver_t bochs_driver = {
    "bochs",
    0x1234,
    0x1111,
    0xFF,
    0xFF,
    bochs_pci_probe,
};

static uint16_t dispi_read(uint16_t idx)
{
    outw(BOCHS_INDEX, idx);
    return inw(BOCHS_DATA);
}

static void dispi_write(uint16_t idx, uint16_t v)
{
    outw(BOCHS_INDEX, idx);
    outw(BOCHS_DATA, v);
}

void bochs_modeset(struct boot_info *boot)
{
    int i;
    const pci_dev_t *vga = NULL;
    uint16_t id;
    uint64_t lfb;
    uint64_t vram;
    uint16_t w = 0;
    uint16_t h = 0;
    uint16_t cand[5][2];
    int ncand = 0;

    if (boot == NULL)
        return;
    /* 走 PCI 驱动注册表认领（替代原来的手写扫描循环）；
     * 调用位点不变：仍必须在 init_vmm 映射显存之前完成。 */
    if (pci_register_driver(&bochs_driver) == 0)
        pci_bind_drivers();
    for (i = 0; i < pci_count(); i++)
    {
        const pci_dev_t *d = pci_get(i);

        if (d != NULL && d->bound == &bochs_driver)
        {
            vga = d;
            break;
        }
    }
    if (vga == NULL)
    {
        log_success("BOCHS", "no std vga, keep GOP\n");
        return;
    }
    log_success("BOCHS", "bound %04x:%04x (drv %s)\n", vga->vendor,
                vga->device, vga->bound != NULL ? vga->bound->name : "-");
    if (!vga->bars[0].present || vga->bars[0].is_io)
    {
        log_success("BOCHS", "no LFB bar, keep GOP\n");
        return;
    }
    lfb = vga->bars[0].addr;
    vram = vga->bars[0].size;
    id = dispi_read(BOCHS_ID);
    log_success("BOCHS", "dispi id=0x%x lfb=0x%llx vram=0x%llx\n", id,
                (unsigned long long)lfb, (unsigned long long)vram);
    if (id < 0xB0C4 || id == 0xFFFF)
    {
        log_success("BOCHS", "dispi too old, keep GOP\n");
        return;
    }
    /* csos.cfg resolution= 优先（精确值，不降档；失败回 GOP） */
    if (g_boot_config.disp_w != 0 && g_boot_config.disp_h != 0)
    {
        cand[0][0] = (uint16_t)g_boot_config.disp_w;
        cand[0][1] = (uint16_t)g_boot_config.disp_h;
        ncand = 1;
    }
    else
    {
        /* 自动：按显存取最高可装档 */
        for (i = 0; i < (int)(sizeof(g_modes) / sizeof(g_modes[0])); i++)
        {
            cand[i][0] = g_modes[i][0];
            cand[i][1] = g_modes[i][1];
        }
        ncand = (int)(sizeof(g_modes) / sizeof(g_modes[0]));
    }
    for (i = 0; i < ncand; i++)
    {
        uint64_t need = (uint64_t)cand[i][0] * cand[i][1] * 4ULL;

        if (need <= vram)
        {
            w = cand[i][0];
            h = cand[i][1];
            break;
        }
    }
    if (w == 0)
    {
        log_success("BOCHS", "vram too small, keep GOP\n");
        return;
    }
    dispi_write(BOCHS_ENABLE, 0); /* 先关显示再改模式 */
    dispi_write(BOCHS_XRES, w);
    dispi_write(BOCHS_YRES, h);
    dispi_write(BOCHS_BPP, 32);
    dispi_write(BOCHS_VIRT_W, w);
    dispi_write(BOCHS_VIRT_H, h);
    dispi_write(BOCHS_X_OFF, 0);
    dispi_write(BOCHS_Y_OFF, 0);
    dispi_write(BOCHS_ENABLE, BOCHS_EN_ENABLED | BOCHS_EN_LFB);
    if (dispi_read(BOCHS_XRES) != w || dispi_read(BOCHS_YRES) != h ||
        !(dispi_read(BOCHS_ENABLE) & BOCHS_EN_ENABLED))
    {
        log_success("BOCHS", "modeset verify failed, keep GOP\n");
        return;
    }
    boot->framebuffer_base = lfb;
    boot->framebuffer_width = w;
    boot->framebuffer_height = h;
    boot->framebuffer_pixels_per_scanline = w;
    boot->framebuffer_pixel_format = 1; /* Bochs 32bpp 为 BGRX */
    boot->framebuffer_phys_w_mm = 0;    /* 无 EDID，按未知处理 */
    boot->framebuffer_phys_h_mm = 0;
    log_success("BOCHS", "%ux%ux32 lfb=0x%llx\n", w, h,
                (unsigned long long)lfb);
    /* 注册显示后端：MMIO 直写无需 flush，只需在 present 前等回扫 */
    display_set_ops(bochs_wait_vblank, NULL);
    /* 缓存运行时 modeset 所需参数：boot_info 是 UEFI 一次性内存，
     * 返回后即不可再碰 */
    g_lfb = lfb;
    g_vram = vram;
    g_bochs_ready = 1;
}

/* 运行时切换分辨率：与开机同一套 DISPI 流程（关显示→改模式→验参）。
 * 显存描述与 console 几何随后刷新；compositor 侧重读 /dev/fb0 即跟上。
 * 失败尽力恢复原模式。 */
int bochs_set_mode(uint32_t w, uint32_t h)
{
    uint64_t need;
    uint16_t ow;
    uint16_t oh;

    if (!g_bochs_ready)
        return -ENODEV;
    if (w < 640 || w > 4096 || h < 480 || h > 4096)
        return -EINVAL;
    need = (uint64_t)w * (uint64_t)h * 4ULL;
    if (need > g_vram)
        return -ENOMEM;
    ow = dispi_read(BOCHS_XRES);
    oh = dispi_read(BOCHS_YRES);
    if (ow == (uint16_t)w && oh == (uint16_t)h)
        return 0; /* 已是目标模式 */
    dispi_write(BOCHS_ENABLE, 0);
    dispi_write(BOCHS_XRES, (uint16_t)w);
    dispi_write(BOCHS_YRES, (uint16_t)h);
    dispi_write(BOCHS_BPP, 32);
    dispi_write(BOCHS_VIRT_W, (uint16_t)w);
    dispi_write(BOCHS_VIRT_H, (uint16_t)h);
    dispi_write(BOCHS_X_OFF, 0);
    dispi_write(BOCHS_Y_OFF, 0);
    dispi_write(BOCHS_ENABLE, BOCHS_EN_ENABLED | BOCHS_EN_LFB);
    if (dispi_read(BOCHS_XRES) != (uint16_t)w ||
        dispi_read(BOCHS_YRES) != (uint16_t)h ||
        !(dispi_read(BOCHS_ENABLE) & BOCHS_EN_ENABLED))
    {
        /* 恢复原模式再报错，避免停在黑屏 */
        dispi_write(BOCHS_ENABLE, 0);
        dispi_write(BOCHS_XRES, ow);
        dispi_write(BOCHS_YRES, oh);
        dispi_write(BOCHS_BPP, 32);
        dispi_write(BOCHS_VIRT_W, ow);
        dispi_write(BOCHS_VIRT_H, oh);
        dispi_write(BOCHS_ENABLE, BOCHS_EN_ENABLED | BOCHS_EN_LFB);
        log_failure("BOCHS", "set %ux%u failed, restored %ux%u\n",
                    w, h, ow, oh);
        return -EIO;
    }
    if (vmm_framebuffer_resize(g_lfb, w, h) != 0)
    {
        log_failure("BOCHS", "mode %ux%u set but fb remap failed\n", w, h);
        return -EIO;
    }
    fb_console_resize(g_lfb, w, w, h);
    log_success("BOCHS", "mode %ux%ux32 lfb=0x%llx\n", w, h,
                (unsigned long long)g_lfb);
    return 0;
}
