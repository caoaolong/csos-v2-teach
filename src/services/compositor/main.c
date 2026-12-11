#include "comp.h"
#include "fatal.h"
#include "tfont.h"
#include <stdio.h>
#include <unistd.h>
#include <fbinfo.h>
#include <input.h>
#include <comp_ipc.h>

/* 用户态致命错误阻断：compositor 已无法继续，交还帧缓冲让内核 console
 * 显示错误，然后永久 sleep；内核、网络与其他任务不受影响。 */
void comp_fatal(const char *reason)
{
    /* 先清屏上屏，再交还帧缓冲：console 重绘文本区后，LOGO 区不会再残留 */
    if (g_width != 0 && g_height != 0 && g_px != NULL)
    {
        comp_fill(0, 0, g_width, g_height, 0x000F0F12u);
        fbctl(FB_WAIT_VBLANK);
        present_frame();
        fbctl(FB_FLUSH);
    }
    (void)fbctl(FB_RELEASE);
    printf("COMP: fatal: %s\n", reason);
    printf("compositor blocked; kernel keeps running\n");
    for (;;)
        sleep(1000);
}

int main(int argc, char **argv)
{
    fb_info_t info;    long fd;
    long n;
    uint32_t *px;
    int mfd;
    int kfd;

    /* 打开FrameBuffer */
    fd = open("/dev/fb0", O_RDONLY);
    if (fd < 0)
    {
        log_failure("COMP", "open /dev/fb0 failed\n");
        exit(1);
    }

    /* 获取FrameBuffer信息 */
    n = read(fd, &info, sizeof(info));
    if (n != (long)sizeof(info))
    {
        log_failure("COMP", "fb info read failed n=%ld\n", n);
        exit(1);
    }
    close((int)fd);

    /* 获取屏幕绘制归属权 */
    if (fbctl(FB_ACQUIRE) != 0)
    {
        log_failure("COMP", "fb acquire failed\n");
        exit(1);
    }

    /* 获取FrameBuffer映射地址 */
    px = (uint32_t *)fbmap();
    if (px == (void *)0 || px == (void *)-1)
    {
        log_failure("COMP", "fbmap failed\n");
        exit(1);
    }
    /* 初始化渲染参数 */
    if (render_init(px, info.pitch / 4, info.width, info.height,
                    info.phys_w_mm) != 0)
    {
        log_failure("COMP", "bad fb geometry %ux%u pitch %u\n",
                    info.width, info.height, info.pitch);
        exit(1);
    }
    /* 打开鼠标事件读取通道 */
    mfd = (int)open("/dev/mouse0", O_RDONLY | O_NONBLOCK);
    if (mfd < 0)
    {
        log_failure("COMP", "open /dev/mouse0 failed\n");
        exit(1);
    }
    /* 打开键盘事件读取通道 */
    kfd = (int)open("/dev/kbd0", O_RDONLY | O_NONBLOCK);
    if (kfd < 0)
    {
        log_failure("COMP", "open /dev/kbd0 failed\n");
        exit(1);
    }

    /* 字体路径由 init 从 /etc/system/font.cfg 读出后经 argv 传入 */
    tfont_set_paths(argc > 1 ? argv[1] : "", argc > 2 ? argv[2] : "");
    tfont_init();
    if (!g_tfont_ok)
        comp_fatal("font: vector font unavailable");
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
        ipc_flush_geoms();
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
