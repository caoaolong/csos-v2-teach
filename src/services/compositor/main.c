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

    tfont_init(); /* Step 0：探测矢量字体，缺文件回退点阵 */
    log_success("COMP", "input ready %ux%u, waiting client\n",
                g_width, g_height);
    if (ipc_handshake() != 0) /* 打开即返（皆非阻塞），等首个 CREATE 才算连接 */
        exit(1);
    repaint_all(); /* 桌面 + 任务栏按钮 + 光标：无客户端时也要画全 */
    for (;;)
    {
        int busy = 0;

        busy |= display_poll_reinit(); /* modeset 后重建（平时一次读即返） */
        busy |= poll_mouse(mfd);
        busy |= poll_keyboard(kfd);
        busy |= ipc_poll_rendezvous();
        busy |= ipc_poll_privates();
        composite_pending(); /* 脏窗拼上屏（光标隐藏下一次完成） */
        if (g_dirty)
        {
            fbctl(FB_WAIT_VBLANK); /* 消隐期开头再搬运：撕裂只在这里 */
            present_frame();       /* 一轮最多上屏一次 */
            fbctl(FB_FLUSH); /* virtio-gpu 推给宿主；直写显存设备为空操作 */
            composite_ack(); /* 已上屏脏区发 FRAME_DONE，供客户端背压 */
        }
        if (!busy)
            sleep(5); /* 都无事：让出 CPU，避免空转 */
    }
    return 0;
}
