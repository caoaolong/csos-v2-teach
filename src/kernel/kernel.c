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
#include <kernel/net/dhcp.h>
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

static void init_display(boot_info_t *boot)
{
    boot_info_t gop = *boot;
    const char *render = g_boot_config.render;

    if (kernel_strcmp(render, "bochs") == 0)
    {
        if (bochs_modeset(boot) != 0)
        {
            log_failure("GPU", "render=bochs failed, using GOP\n");
            *boot = gop;
            return;
        }
        if (vmm_framebuffer_update(boot) != 0)
        {
            log_failure("GPU", "bochs framebuffer remap failed, using GOP\n");
            *boot = gop;
            (void)vmm_framebuffer_update(boot);
        }
    }
    else if (kernel_strcmp(render, "virtio-gpu") == 0)
    {
        if (virtio_gpu_reserve(boot) != 0)
        {
            log_failure("GPU", "render=virtio-gpu unavailable, using GOP\n");
            *boot = gop;
            return;
        }
        if (vmm_framebuffer_update(boot) != 0)
        {
            log_failure("GPU", "virtio framebuffer remap failed, using GOP\n");
            *boot = gop;
            (void)vmm_framebuffer_update(boot);
            return;
        }
        if (virtio_gpu_start() != 0)
        {
            log_failure("GPU", "virtio-gpu start failed, using GOP\n");
            *boot = gop;
            (void)vmm_framebuffer_update(boot);
        }
    }
    else
    {
        /* gop：直接使用固件 framebuffer；未知值已由 boot_config_summary 报告 */
    }
}

void kernel_main(boot_info_t *boot_info)
{
    /* 解析配置文件 */
    parse_apply_boot_config(boot_info);
    boot_config_summary();

    /* CPU 与异常基础 */
    init_gdt();
    init_idt();
    init_syscall();

    /* PCI 初始化 */
    init_pci();

    /* 内存与显示 */
    init_pmm(boot_info);
    init_vmm(boot_info);
    init_heap();
    init_display(boot_info);
    fb_console_init_boot(boot_info);
    fb_console_announce();

    /* 中断控制器、定时器、调度 */
    init_acpi(boot_info);
    init_lapic();
    tss_load();
    init_ioapic();
    init_kbd();
    init_mouse();
    init_apic_timer(APIC_TIMER_DEFAULT_HZ);
    init_sched();
    init_smp();

    /* 块设备、VFS、设备节点 */
    init_ata();
    init_vfs();
    init_vdev();
    init_devfs();
    init_devices();
    pci_dump_devices();
    init_partitions();
    init_mounts();
    netcfg_init();
    {
        csos_netcfg_t netcfg;

        netcfg_get(&netcfg);
        if (netcfg.dhcp)
            (void)dhcp_acquire();
    }

    /* 进入用户态 */
    if (task_create_pinned(user_task, "init") == NULL)
        panic("FATAL: user task_create failed\n");
    if (task_create_pinned(usb_bootstrap, "usb") == NULL)
        log_failure("USB", "task create failed\n");

    __asm__ volatile("sti");
}
