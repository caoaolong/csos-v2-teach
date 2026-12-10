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
    if (info.bpp != 32 || info.width < 16 || info.height < 16 ||
        info.pitch < info.width * 4u || (info.pitch & 3u) != 0)
    {
        log_failure("COMP", "bad fb info %ux%u pitch %u bpp %u\n",
                    info.width, info.height, info.pitch, info.bpp);
        exit(1);
    }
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
    if (render_init(px, info.pitch / 4, info.width, info.height,
                    info.phys_w_mm) != 0)
    {
        log_failure("COMP", "bad fb geometry %ux%u pitch %u\n",
                    info.width, info.height, info.pitch);
        exit(1);
    }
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
    /* 首帧桌面上屏：启动过程自 LOGO 直接跳变至这一帧 */
    fbctl(FB_WAIT_VBLANK);
    present_frame();
    fbctl(FB_FLUSH);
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
