#include <stddef.h>
#include <stdint.h>
#include <kernel/kernel.h>
#include <kernel/serial.h>
#include <kernel/gdt.h>
#include <kernel/idt.h>
#include <kernel/memory/pmm.h>
#include <kernel/memory/vmm.h>
#include <kernel/memory/heap.h>
#include <kernel/gfx/fb.h>
#include <kernel/gfx/console.h>
#include <kernel/pic.h>
#include <kernel/pit.h>
#include <kernel/acpi.h>
#include <kernel/pci.h>
#include <kernel/gpu/bochs.h>
#include <kernel/gpu/virtio_gpu.h>
#include <kernel/apic.h>
#include <kernel/apic/ioapic.h>
#include <kernel/kbd.h>
#include <kernel/mouse.h>
#include <kernel/usb/uhci.h>
#include <kernel/timer.h>
#include <kernel/tss.h>
#include <kernel/sched.h>
#include <kernel/string.h>
#include <kernel/smp.h>
#include <kernel/panic.h>
#include <kernel/user.h>
#include <kernel/syscall.h>
#include <kernel/ata/ata.h>
#include <kernel/fs/devfs.h>
#include <kernel/vdev.h>
#include <kernel/devices.h>
#include <kernel/string.h>
#include <kernel/part/part.h>
#include <kernel/fs/mount.h>
#include <kernel/net/netcfg.h>
#include <kernel/config.h>
#include <kernel/fd.h>

static void fb_console_announce()
{
    uint32_t cols = 0;
    uint32_t rows = 0;

    fb_console_size(&cols, &rows);
    log_success("CONSOLE", "READY %ux%u\n", cols, rows);
}

static void user_task()
{
    fd_init_std(sched_current());
    user_enter_init(g_boot_config.init);
    for (;;)
        __asm__ volatile("hlt");
}

void kernel_main(boot_info_t *boot_info)
{
    boot_info_t gop_boot;
    int render_bochs;
    int render_virtio;
    int virtio_reserved = 0;

    parse_apply_boot_config(boot_info);
    boot_config_summary();

    gop_boot = *boot_info;
    render_bochs = kernel_strcmp(g_boot_config.render, "bochs") == 0;
    render_virtio = kernel_strcmp(g_boot_config.render, "virtio-gpu") == 0;

    /* ---- CPU 与异常基础 ---- */
    init_gdt();
    init_idt();
    init_syscall();

    /* ---- PCI：只扫描并使能 ---- */
    init_pci();

    /* ---- 显示与内存 ---- */
    /* 渲染方式由 csos.cfg 的 render=bochs|virtio-gpu|gop 显式决定。 */
    if (render_bochs)
        bochs_modeset(boot_info); /* 仅配置空间 / IO，须在 PMM 之前 */
    init_pmm(boot_info);
    if (render_virtio)
    {
        if (virtio_gpu_reserve(boot_info) == 0)
            virtio_reserved = 1;
        else
        {
            log_failure("GPU", "render=virtio-gpu unavailable, using GOP\n");
            *boot_info = gop_boot;
        }
    }
    init_vmm(boot_info);
    if (virtio_reserved && virtio_gpu_start() != 0)
    {
        log_failure("GPU", "virtio-gpu start failed, using GOP\n");
        *boot_info = gop_boot;
        (void)vmm_framebuffer_update(boot_info);
    }
    init_heap();        /* console 文本缓冲要 kmalloc */

    fb_console_init_boot(boot_info);
    fb_console_announce();

    /* ---- 中断控制器、定时器、调度 ---- */
    init_acpi(boot_info);
    init_lapic();
    tss_load();
    init_ioapic();
    init_kbd();
    init_mouse();
    init_apic_timer(APIC_TIMER_DEFAULT_HZ);
    init_sched();
    init_smp();

    /* ---- 块设备、VFS、设备节点 ---- */
    init_ata();
    init_vfs();
    init_vdev();
    init_devfs();
    init_devices();
    pci_dump_devices(); /* 驱动此刻才全部绑定，drv 列完整 */
    init_partitions();
    init_mounts();
    netcfg_init(); /* 配置文件在挂载后才可读 */

    /* ---- 首个用户任务与后台任务；sti 之后调度器才开始运行 ---- */
    if (task_create_pinned(user_task, "init") == NULL)
        panic("FATAL: user task_create failed\n");
    if (task_create_pinned(usb_bootstrap, "usb") == NULL)
        log_failure("USB", "task create failed\n");

    __asm__ volatile("sti");
}
