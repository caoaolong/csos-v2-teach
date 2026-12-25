#include <kernel/devices.h>
#include <kernel/serial.h>
#include <kernel/ata/ata_dev.h>
#include <kernel/kbd.h>
#include <kernel/mouse.h>
#include <kernel/dev/mem_dev.h>
#include <kernel/dev/random_dev.h>
#include <kernel/dev/timer_dev.h>
#include <kernel/dev/console_dev.h>
#include <kernel/dev/fb_dev.h>
#include <kernel/net/netdev.h>

void init_devices()
{
    init_serial_dev();
    init_console_dev();
    init_fb_dev();
    init_ata_dev();
    init_kbd_dev();
    init_mouse_dev();
    init_mem_dev();
    init_random_dev();
    init_timer_dev();
    init_net_dev();
}
