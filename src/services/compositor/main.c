#include "comp.h"
#include "app_icons.h"
#include "calendar.h"
#include "desktop.h"
#include "desktop_bg.h"
#include "i18n.h"
#include "ime.h"
#include "tfont.h"
#include <stdio.h>
#include <unistd.h>
#include <poll.h>
#include <fbinfo.h>
#include <input.h>
#include <comp_ipc.h>
#include <system_defs.h>

void comp_fatal(const char *reason)
{
    /* 先清屏上屏，再交还帧缓冲：console 重绘文本区后，LOGO 区不会再残留 */
    if (g_width != 0 && g_height != 0 && g_px != NULL)
    {
        comp_fill(0, 0, g_width, g_height, 0x000F0F12u);
        fbctl(FB_WAIT_VBLANK);
        present_frame();
    }
    (void)fbctl(FB_RELEASE);
    printf("COMP: fatal: %s\n", reason);
    printf("compositor blocked; kernel keeps running\n");
    for (;;)
        sleep(1000);
}

#define COMP_POLL_MAX 128
#define COMP_IDLE_WAIT_MS 200

static void comp_wait_events(int mfd, int kfd, int timeout_ms)
{
    struct pollfd pfds[COMP_POLL_MAX];
    int fds[COMP_POLL_MAX];
    int n = 0;
    int extra;
    int i;

    if (mfd >= 0 && n < COMP_POLL_MAX)
    {
        pfds[n].fd = mfd;
        pfds[n].events = POLLIN;
        pfds[n].revents = 0;
        n++;
    }
    if (kfd >= 0 && n < COMP_POLL_MAX)
    {
        pfds[n].fd = kfd;
        pfds[n].events = POLLIN;
        pfds[n].revents = 0;
        n++;
    }
    if (n < COMP_POLL_MAX)
    {
        extra = ipc_collect_poll_fds(fds, COMP_POLL_MAX - n);
        for (i = 0; i < extra; i++)
        {
            pfds[n].fd = fds[i];
            pfds[n].events = POLLIN;
            pfds[n].revents = 0;
            n++;
        }
    }
    if (n == 0)
    {
        if (timeout_ms > 0)
            sleep((unsigned long)timeout_ms);
        return;
    }
    (void)poll(pfds, (unsigned long)n, timeout_ms);
}

int main()
{
    fb_info_t info;
    long fd;
    long n;
    uint32_t *px;
    int mfd;
    int kfd;

    cs_desktop_init();
    comp_i18n_init();
    ime_init(g_lang ? 1 : 0);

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

    /* 配置字体 */
    tfont_set_paths(CSOS_FONT_MAIN_PATH, CSOS_FONT_CJK_PATH);
    tfont_init();
    if (!g_tfont_ok)
        comp_fatal("font: vector font unavailable");
    (void)app_icons_load(CSOS_APP_ICONS_PATH);
    (void)desktop_bg_init(g_width, g_height);
    cs_desktop_icons_init();
    log_success("COMP", "input ready %ux%u, waiting client\n",
                g_width, g_height);

    /* 创建 compositor 的 socketpair 监听 */
    if (ipc_listen() != 0)
        exit(1);

    /* 重绘屏幕 */
    repaint_all();

    /* 双缓冲机制中绘制备用帧 */
    fbctl(FB_WAIT_VBLANK);
    present_frame();

    /* 主事件循环 */
    for (;;)
    {
        int busy = 0;

        /* 实时适配当前分辨率 */
        busy |= display_poll_reinit();
        /* 读取鼠标事件 */
        busy |= poll_mouse(mfd);
        /* 读取键盘事件 */
        busy |= poll_keyboard(kfd);
        /* 接收 socketpair 客户端连接 */
        busy |= ipc_poll_accept();
        /* 读取私有 socketpair 消息 */
        busy |= ipc_poll_privates();
        /* 任务栏时钟分钟变化时重画任务栏 */
        taskbar_tick();
        /* 日历跨日/专注计时更新 */
        calendar_tick();
        /* 读取 spawn 响应 */
        spawn_poll_resp();
        /* 发送 socketpair 几何更新 */
        ipc_flush_geoms();
        /* 合并消息 */
        composite_pending();
        /* 重绘更新 */
        if (g_dirty)
        {
            fbctl(FB_WAIT_VBLANK);
            present_frame();
        }
        composite_ack();
        if (!busy)
            comp_wait_events(mfd, kfd, COMP_IDLE_WAIT_MS);
    }
    return 0;
}
