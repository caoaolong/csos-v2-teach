#include <stddef.h>
#include <stdint.h>
#include <kernel/kernel.h>
#include <kernel/serial.h>
#include <kernel/assert.h>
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
#include <kernel/sched.h>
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
#include <kernel/config.h>
#include <kernel/fd.h>

static void user_task()
{
    /* 当前任务即用户任务，先建标准流再进用户态 */
    fd_init_std(sched_current());
    user_enter_init(g_boot_config.init);
    /* 用户入口不返回 */
    for (;;)
        __asm__ volatile("hlt");
}

void kernel_main(boot_info_t *boot_info)
{
    parse_apply_boot_config(boot_info);
    boot_config_summary();

    init_gdt();
    init_idt();
    init_syscall();

    init_pci(); /* 纯枚举，只用端口 IO + 串口，可先于 PMM */
    bochs_modeset(boot_info); /* 抢在映射显存前改写 boot_info；失败即保持 GOP */
    init_pmm(boot_info);
    /* -vga none + virtio-gpu：EfiBoot 拿不到线性显存（GOP 是 BltOnly），
     * 这里认领设备并自建后备缓冲改写 boot_info，仍在 init_vmm 之前。 */
    virtio_gpu_reserve(boot_info);
    init_vmm(boot_info);
    /* MMIO 映射、virtio 握手、控制队列、2D 资源与 scanout（只动 map_page，
     * 不再改 boot_info）。 */
    virtio_gpu_start();
    init_heap();

    /* 初始化启动画面与文本区 */
    fb_console_init_boot(boot_info);
    {
        uint32_t cols = 0;
        uint32_t rows = 0;

        fb_console_size(&cols, &rows);
        log_success("CONSOLE", "READY %ux%u\n", cols, rows);
    }

    init_acpi(boot_info);
    init_lapic();
    init_ioapic();
    init_kbd();
    init_mouse();
    init_apic_timer(APIC_TIMER_DEFAULT_HZ);
    init_sched();
    init_smp();

    init_ata();

    init_vfs();
    init_vdev();
    init_devfs();
    init_devices();
    init_partitions();
    init_mounts();

    if (task_create_pinned(user_task, "init") == NULL)
        panic("FATAL: user task_create failed\n");
    /* USB 任务：UHCI 枚举 + 键盘轮询（独立任务，msleep 可用） */
    if (task_create_pinned(usb_bootstrap, "usb") == NULL)
        log_failure("USB", "task create failed\n");

    __asm__ volatile("sti");
}
