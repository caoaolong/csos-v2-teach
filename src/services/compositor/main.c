#include "comp.h"
#include "app_icons.h"
#include "calendar.h"
#include "i18n.h"
#include "ime.h"
#include "tfont.h"
#include <stdio.h>
#include <signal.h>
#include <unistd.h>
#include <poll.h>
#include <fbinfo.h>
#include <input.h>
#include <comp_ipc.h>
#include <system_defs.h>

#define COMP_POLL_MAX 128
#define COMP_IDLE_WAIT_MS 200

static int compositor_init(cs_compositor_t *self);
static int compositor_run(cs_compositor_t *self);
static void compositor_wait_events(cs_compositor_t *self, int timeout_ms);
static void compositor_fatal(cs_compositor_t *self, const char *reason)
    __attribute__((noreturn));

cs_compositor_t g_compositor = {
    .mouse_fd = -1,
    .key_fd = -1,
    .init = compositor_init,
    .run = compositor_run,
    .wait_events = compositor_wait_events,
    .fatal = compositor_fatal,
};

static void compositor_fatal(cs_compositor_t *self, const char *reason)
{
    /* 先清屏上屏，再交还帧缓冲：console 重绘文本区后，LOGO 区不会再残留 */
    if (self->renderer.width != 0 && self->renderer.height != 0 && self->renderer.px != NULL)
    {
        g_compositor.renderer.fill(&g_compositor.renderer, 0, 0, self->renderer.width, self->renderer.height, 0x000F0F12u);
        fbctl(FB_WAIT_VBLANK);
        g_compositor.renderer.present(&g_compositor.renderer);
    }
    (void)fbctl(FB_RELEASE);
    printf("COMP: fatal: %s\n", reason);
    printf("compositor blocked; kernel keeps running\n");
    for (;;)
        sleep(1000);
}

static void compositor_wait_events(cs_compositor_t *self, int timeout_ms)
{
    struct pollfd pfds[COMP_POLL_MAX];
    int fds[COMP_POLL_MAX];
    int n = 0;
    int extra;
    int i;

    if (self->mouse_fd >= 0 && n < COMP_POLL_MAX)
    {
        pfds[n].fd = self->mouse_fd;
        pfds[n].events = POLLIN;
        pfds[n].revents = 0;
        n++;
    }
    if (self->key_fd >= 0 && n < COMP_POLL_MAX)
    {
        pfds[n].fd = self->key_fd;
        pfds[n].events = POLLIN;
        pfds[n].revents = 0;
        n++;
    }
    if (n < COMP_POLL_MAX)
    {
        extra = self->ipc.collect_poll_fds(&self->ipc, fds, COMP_POLL_MAX - n);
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

static int compositor_init(cs_compositor_t *self)
{
    fb_info_t info;
    long fd;
    long n;
    uint32_t *px;

    /* 客户端异常断开时写 socket 不能把整个合成器带走 */
    (void)signal(SIGPIPE, SIG_IGN);
    cs_desktop_init(&self->desktop);
    cs_renderer_init(&self->renderer, self);
    cs_cursor_init(&self->cursor, self);
    cs_ipc_init(&self->ipc, self);
    cs_switcher_init(&self->switcher, self);
    cs_startmenu_init(&self->startmenu, self);
    cs_login_init(&self->login, self);
    comp_i18n_init();
    ime_init(g_lang ? 1 : 0);

    /* 打开FrameBuffer */
    fd = open("/dev/fb0", O_RDONLY);
    if (fd < 0)
    {
        log_failure("COMP", "open /dev/fb0 failed\n");
        return -1;
    }

    /* 获取FrameBuffer信息 */
    n = read(fd, &info, sizeof(info));
    if (n != (long)sizeof(info))
    {
        log_failure("COMP", "fb info read failed n=%ld\n", n);
        close((int)fd);
        return -1;
    }
    close((int)fd);

    /* 获取屏幕绘制归属 */
    if (fbctl(FB_ACQUIRE) != 0)
    {
        log_failure("COMP", "fb acquire failed\n");
        return -1;
    }

    /* 获取FrameBuffer映射地址 */
    px = (uint32_t *)fbmap();
    if (px == (void *)0 || px == (void *)-1)
    {
        log_failure("COMP", "fbmap failed\n");
        return -1;
    }
    /* 初始化渲染参数 */
    if (self->renderer.init(&self->renderer, px, info.pitch / 4, info.width,
                            info.height, info.phys_w_mm) != 0)
    {
        log_failure("COMP", "bad fb geometry %ux%u pitch %u\n",
                    info.width, info.height, info.pitch);
        return -1;
    }
    cs_taskbar_init(&self->taskbar, self);
    /* 打开鼠标事件读取通道 */
    self->mouse_fd = (int)open("/dev/mouse0", O_RDONLY | O_NONBLOCK);
    if (self->mouse_fd < 0)
    {
        log_failure("COMP", "open /dev/mouse0 failed\n");
        return -1;
    }
    /* 打开键盘事件读取通道 */
    self->key_fd = (int)open("/dev/kbd0", O_RDONLY | O_NONBLOCK);
    if (self->key_fd < 0)
    {
        log_failure("COMP", "open /dev/kbd0 failed\n");
        return -1;
    }

    /* 配置字体 */
    tfont_set_paths(CSOS_FONT_MAIN_PATH, CSOS_FONT_CJK_PATH);
    tfont_init();
    if (!g_tfont_ok)
        self->fatal(self, "font: vector font unavailable");
    (void)app_icons_load(CSOS_APP_ICONS_PATH);
    self->desktop.init(&self->desktop, self->renderer.width, self->renderer.height);
    self->login.begin(&self->login);
    log_success("COMP", "input ready %ux%u, waiting client\n",
                self->renderer.width, self->renderer.height);

    /* 创建 compositor 的 socketpair 监听 */
    if (self->ipc.listen(&self->ipc) != 0)
        return -1;

    /* 重绘屏幕 */
    repaint_all();

    /* 双缓冲机制中绘制备用帧 */
    fbctl(FB_WAIT_VBLANK);
    g_compositor.renderer.present(&g_compositor.renderer);
    return 0;
}

static int compositor_run(cs_compositor_t *self)
{
    for (;;)
    {
        int busy = 0;

        /* 实时适配当前分辨率 */
        busy |= g_compositor.renderer.poll_reinit(&g_compositor.renderer);
        /* 读取鼠标事件 */
        busy |= poll_mouse(self->mouse_fd);
        /* 读取键盘事件 */
        busy |= poll_keyboard(self->key_fd);
        /* 接收 socketpair 客户端连接 */
        busy |= self->ipc.poll_accept(&self->ipc);
        /* 读取私有 socketpair 消息 */
        busy |= self->ipc.poll_privates(&self->ipc);
        /* 任务栏时钟分钟变化时重画任务栏 */
        g_compositor.taskbar.tick(&g_compositor.taskbar);
        /* 日历跨日/专注计时更新 */
        calendar_tick();
        /* 读取 spawn 响应 */
        self->ipc.spawn_poll_resp(&self->ipc);
        /* 发送 socketpair 几何更新 */
        self->ipc.flush_geoms(&self->ipc);
        /* 合并消息 */
        g_compositor.renderer.composite_pending(&g_compositor.renderer);
        /* 重绘更新 */
        if (self->renderer.dirty)
        {
            fbctl(FB_WAIT_VBLANK);
            g_compositor.renderer.present(&g_compositor.renderer);
        }
        self->ipc.composite_ack(&self->ipc);
        if (!busy)
            self->wait_events(self, COMP_IDLE_WAIT_MS);
    }
    return 0;
}

int main()
{
    if (g_compositor.init(&g_compositor) != 0)
        return 1;
    return g_compositor.run(&g_compositor);
}
