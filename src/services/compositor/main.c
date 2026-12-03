#include "comp.h"
#include "tfont.h"
#include <stdio.h>
#include <errno.h>
#include <unistd.h>
#include <fbinfo.h>
#include <input.h>
#include <comp_ipc.h>

int main()
{
    fb_info_t info;
    long fd;
    long n;
    uint32_t *px;
    int mfd;
    int kfd;

    fd = open("/dev/fb0", O_RDONLY);
    if (fd < 0)
    {
        log_failure("COMP", "open /dev/fb0 failed\n");
        exit(1);
    }
    n = read(fd, &info, sizeof(info));
    if (n != (long)sizeof(info))
    {
        log_failure("COMP", "fb info read failed n=%ld\n", n);
        exit(1);
    }
    close((int)fd);
    if (fbctl(FB_ACQUIRE) != 0)
    {
        log_failure("COMP", "fb acquire failed\n");
        exit(1);
    }
    px = (uint32_t *)fbmap();
    if (px == (void *)0 || px == (void *)-1)
    {
        log_failure("COMP", "fbmap failed\n");
        exit(1);
    }
    render_init(px, info.pitch / 4, info.width, info.height,
                info.phys_w_mm);
    /* 交接缝：清屏写的是后备缓冲，先搬一次上屏，别让内核 console
       的末帧（INIT 日志行）挂屏到字体装填+握手之后 */
    fbctl(FB_WAIT_VBLANK);
    present_frame();
    fbctl(FB_FLUSH);

    mfd = (int)open("/dev/mouse0", O_RDONLY | O_NONBLOCK);
    if (mfd < 0)
    {
        log_failure("COMP", "open /dev/mouse0 failed\n");
        exit(1);
    }
    kfd = (int)open("/dev/kbd0", O_RDONLY | O_NONBLOCK);
    if (kfd < 0)
    {
        log_failure("COMP", "open /dev/kbd0 failed\n");
        exit(1);
    }

    tfont_init();
    if (!g_tfont_ok)
        tfont_die();
    log_success("COMP", "input ready %ux%u, waiting client\n",
                g_width, g_height);
    if (ipc_handshake() != 0)
        exit(1);
    repaint_all();
    for (;;)
    {
        int busy = 0;

        busy |= display_poll_reinit();
        busy |= poll_mouse(mfd);
        busy |= poll_keyboard(kfd);
        busy |= ipc_poll_rendezvous();
        busy |= ipc_poll_privates();
        composite_pending();
        if (g_dirty)
        {
            fbctl(FB_WAIT_VBLANK);
            present_frame();
            fbctl(FB_FLUSH);
            composite_ack();
        }
        if (!busy)
            sleep(5);
    }
    return 0;
}
