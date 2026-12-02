#include "comp.h"
#include <stdio.h>
#include <errno.h>
#include <unistd.h>

static int g_cmdfd = -1; /* C→S：读（rendezvous，只收 CREATE） */
static int g_evtfd = -1; /* S→C：写（rendezvous，只发 ASSIGN） */
static comp_reader_t g_cmdr;
/* 大缓冲一律放 bss（用户栈仅一页） */
static uint8_t g_payload[COMP_MAX_PAYLOAD];
static comp_hdr_t g_cmdh;
static uint8_t g_sendb[COMP_MAX_PAYLOAD + sizeof(comp_hdr_t)];

/* S→C 发送（fd 版）：永不阻塞主循环。内核把写错误（无读端/满）统一
 * 收敛为 -1/EAGAIN，用户态无法区分“对端还在路上”与真硬错误，因此
 * 控制帧一律有限重试 ~1s（每次 yield），耗尽仍失败才判对端已走；
 * 流式帧发一次，满即丢（计数）。返回 0=已发送或已丢弃，-1=对端已走。 */
static int evt_send_fd(int fd, uint16_t type, const void *payload,
                       unsigned long len)
{
    int retries;
    int r;

    if (type == COMP_MSG_EVTS || type == COMP_MSG_CURSOR ||
        type == COMP_MSG_FRAME_DONE)
        retries = 0;
    else
        retries = 500;
    for (;;)
    {
        r = comp_try_send(fd, type, payload, len, g_sendb);
        if (r == 0)
            return 0;
        if (retries-- <= 0)
        {
            g_evt_drops++;
            return (type == COMP_MSG_EVTS || type == COMP_MSG_CURSOR ||
                    type == COMP_MSG_FRAME_DONE)
                       ? 0
                       : -1;
        }
        sleep(2);
    }
}

/* 窗口私有对发送 */
int evt_send_on(struct win *w, uint16_t type, const void *payload,
                unsigned long len)
{
    if (w == NULL || w->evtfd < 0)
        return -1;
    return evt_send_fd(w->evtfd, type, payload, len);
}

/* 私有对路径（slot 为窗口槽位） */
static void priv_pipe_path(char *cmd, char *evt, unsigned id)
{
    comp_pipe_path(cmd, 64, COMP_CMD_PAT, id);
    comp_pipe_path(evt, 64, COMP_EVT_PAT, id);
}

void drain_fd(int fd)
{
    uint8_t tmp[256];
    int k;

    if (fd < 0)
        return;
    for (k = 0; k < 256; k++)
    {
        errno = 0;
        if (read(fd, tmp, sizeof(tmp)) <= 0)
            break;
    }
}

/* 转发一批输入事件给指定窗口 */
int forward_events(struct win *w, const input_event_t *evs, long nev)
{
    return evt_send_on(w, COMP_MSG_EVTS, evs,
                       (unsigned long)(nev * (long)sizeof(input_event_t)));
}

int send_cursor(struct win *w)
{
    comp_cursor_t c;

    if (w == NULL)
        return 0;
    if (w->cursor_sent && w->sent_cx == g_cx && w->sent_cy == g_cy)
        return 0;
    c.x = g_cx;
    c.y = g_cy;
    {
        int r = comp_try_send(w->evtfd, COMP_MSG_CURSOR, &c, sizeof(c),
                              g_sendb);

        if (r == 0)
        {
            w->sent_cx = g_cx;
            w->sent_cy = g_cy;
            w->cursor_sent = 1;
            return 0;
        }
        if (r > 0)
        {
            g_evt_drops++; /* 不记已发送，下个主循环同位重发 */
            return 0;
        }
        return -1;
    }
}

/* 下发窗口几何 + 焦点 + 整窗 EXPOSE，末尾补发光标绝对位置 */
int send_win_geom(struct win *w)
{
    comp_win_t gw;
    comp_rect_t dmg;
    uint32_t focused;

    if (w == NULL)
        return -1;
    focused = w->focused ? 1u : 0u;
    gw.x = w->win.x;
    gw.y = w->win.y;
    gw.w = w->win.w;
    gw.h = w->win.h;
    gw.scale = g_scale;
    if (evt_send_on(w, COMP_MSG_WIN_GEOM, &gw, sizeof(gw)) != 0)
        return -1;
    if (evt_send_on(w, COMP_MSG_FOCUS, &focused, sizeof(focused)) != 0)
        return -1;
    dmg.x = 0;
    dmg.y = 0;
    dmg.w = 0;
    dmg.h = 0;
    if (evt_send_on(w, COMP_MSG_EXPOSE, &dmg, sizeof(dmg)) != 0)
        return -1;
    return send_cursor(w); /* CREATE 后客户端立即拿到初始光标位置 */
}

/* 移动落位用：只下发几何 + 焦点 + 光标，不带 EXPOSE。
 * 后备缓冲是真相：纯移动无需客户端重画；尾随 EXPOSE 只会逼整窗
 * 重画、浪费管道。 */
int send_win_geom_move(struct win *w)
{
    comp_win_t gw;
    uint32_t focused;

    if (w == NULL)
        return -1;
    focused = w->focused ? 1u : 0u;
    gw.x = w->win.x;
    gw.y = w->win.y;
    gw.w = w->win.w;
    gw.h = w->win.h;
    gw.scale = g_scale;
    if (evt_send_on(w, COMP_MSG_WIN_GEOM, &gw, sizeof(gw)) != 0)
        return -1;
    if (evt_send_on(w, COMP_MSG_FOCUS, &focused, sizeof(focused)) != 0)
        return -1;
    return send_cursor(w);
}

/* 合成确认：给本轮 present 已上屏脏区的窗口发 FRAME_DONE。
 * 丢失容忍（evt_send 内部 EAGAIN 直接计数丢弃）：下一帧的确认
 * 序号自然超前，客户端按最新序号推进即可。发送失败不断连，
 * 留待下轮 present 重发（damage_shown 保留）。 */
void composite_ack(void)
{
    struct win *w;
    struct win *nx;

    for (w = win_first(); w != NULL; w = nx)
    {
        uint32_t seq;

        nx = win_next(w);
        if (!w->damage_shown)
            continue;
        if (w->shown_seq == w->acked_seq)
        {
            w->damage_shown = 0;
            continue;
        }
        seq = (uint32_t)w->shown_seq;
        if (evt_send_on(w, COMP_MSG_FRAME_DONE, &seq, sizeof(seq)) != 0)
            continue;
        w->acked_seq = w->shown_seq;
        w->damage_shown = 0;
    }
}

/* CREATE 建窗：分配空槽 + 私有对，回 ASSIGN；客户端切私有对后收几何 */
static int on_create(const uint8_t *p, unsigned long len)
{
    uint32_t want_w;
    uint32_t want_h;
    uint32_t cw;
    uint32_t ch;
    uint32_t i;
    unsigned id;
    struct win *w;
    char cpath[64];
    char epath[64];
    uint32_t wid;

    w = win_new();
    if (w == NULL)
    {
        log_failure("COMP", "CREATE ignored (out of memory)\n");
        return 0;
    }
    id = (unsigned)w->seq; /* 私有管道名 + ASSIGN 下发的窗口 id，永不复用 */
    priv_pipe_path(cpath, epath, id);
    if (mkfifo(cpath, 0) != 0 && errno != EEXIST)
    {
        log_failure("COMP", "mkfifo priv cmd failed\n");
        win_teardown(w, "mkfifo failed", 0);
        return -1;
    }
    if (mkfifo(epath, 0) != 0 && errno != EEXIST)
    {
        log_failure("COMP", "mkfifo priv evt failed\n");
        win_teardown(w, "mkfifo failed", 0);
        return -1;
    }
    /* 新堆对象 fd 恒为 -1，直接打开两端（皆非阻塞，打开即返） */
    w->cmdfd = (int)open(cpath, O_RDONLY | O_NONBLOCK);
    w->evtfd = (int)open(epath, O_WRONLY | O_NONBLOCK);
    if (w->cmdfd < 0 || w->evtfd < 0)
    {
        log_failure("COMP", "priv fifo open failed (errno=%d)\n", errno);
        win_teardown(w, "priv fifo open failed", 0);
        return -1;
    }
    comp_reader_init(&w->cmdr);
    w->established = 0;
    w->eof_grace = 0;
    /* rendezvous 上回 ASSIGN，客户端随即切私有对 */
    wid = (uint32_t)id;
    if (evt_send_fd(g_evtfd, COMP_MSG_WIN_ASSIGN, &wid, sizeof(wid)) != 0)
    {
        log_failure("COMP", "ASSIGN failed\n");
        win_teardown(w, "ASSIGN failed", 0);
        return -1;
    }
    g_spawn_pending = 0; /* 等到的 CREATE 消费掉 pending */
    g_spawn_ttl = 0;
    if (len < 8)
        return -1;
    want_w = (uint32_t)p[0] | ((uint32_t)p[1] << 8) |
             ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
    want_h = (uint32_t)p[4] | ((uint32_t)p[5] << 8) |
             ((uint32_t)p[6] << 16) | ((uint32_t)p[7] << 24);
    for (i = 0; i < 31 && i + 8 < len; i++)
    {
        char c = (char)p[8 + i];

        if (c == '\0')
            break;
        w->title[i] = c;
    }
    w->title[i < 31 ? i : 31] = '\0';
    if (w->title[0] == '\0')
    {
        w->title[0] = 'w';
        w->title[1] = 'i';
        w->title[2] = 'n';
        w->title[3] = '\0';
    }
    /* 客户区：0=默认浮动尺寸（3/4 桌面）；新窗层叠错开，可拖动/缩放 */
    {
        uint32_t dh = g_height > taskbar_h() ? g_height - taskbar_h()
                                             : g_height;
        int off;
        int cx0;
        int cy0;

        cw = want_w != 0 ? want_w : g_width * 3 / 4;
        ch = want_h != 0 ? want_h : dh * 3 / 4;
        if (cw > g_width)
            cw = g_width;
        if (ch > dh)
            ch = dh;
        w->frame.w = cw + 2 * COMP_BORDER;
        w->frame.h = ch + 2 * COMP_BORDER + title_h();
        if (w->frame.w > g_width)
            w->frame.w = g_width;
        if (w->frame.h > dh)
            w->frame.h = dh;
        /* 层叠：按当前窗口数错开 48px 一格，范围 ±120，居中展开 */
        off = (int)((unsigned)g_nwin * 48u) % 240 - 120;
        cx0 = (int)((g_width - w->frame.w) / 2) + off;
        cy0 = (int)((dh - w->frame.h) / 2) + off;
        if (cx0 < 0)
            cx0 = 0;
        if (cy0 < 0)
            cy0 = 0;
        if ((uint32_t)cx0 + w->frame.w > g_width)
            cx0 = (int)(g_width - w->frame.w);
        if ((uint32_t)cy0 + w->frame.h > dh)
            cy0 = (int)(dh - w->frame.h);
        if (cx0 < 0)
            cx0 = 0;
        if (cy0 < 0)
            cy0 = 0;
        w->frame.x = (uint32_t)cx0;
        w->frame.y = (uint32_t)cy0;
    }
    win_sync_client(w);
    if (win_sync_buffer(w) != 0)
    {
        win_teardown(w, "buffer OOM", 0);
        return -1;
    }
    win_focus_raise(w); /* 置顶 + 差量合成；EXPOSE 随 GEOM 下发 */
    log_success("COMP", "window %lu '%s' %ux%u scale %u (phys %umm)\n",
                w->seq, w->title, w->win.w, w->win.h, g_scale, g_phys_w_mm);
    if (send_win_geom(w) != 0)
    {
        win_teardown(w, "GEOM failed", 1);
        return -1;
    }
    return 0;
}

/* 排空指定私有 evt 管道残留（id 为建窗序号；调用方保证之后不再写） */
void drain_evt_pipe_slot(unsigned id)
{
    char cpath[64];
    char epath[64];
    int t;

    priv_pipe_path(cpath, epath, id);
    t = (int)open(epath, O_RDONLY | O_NONBLOCK);
    if (t >= 0)
    {
        drain_fd(t);
        close(t);
    }
}

/* 点任务栏启动钮：双 fork 拉起 term；孙进程由 init 接管并回收 */
void spawn_term(void)
{
    spawn_prog("/bin/term", "term");
}

/* 双击桌面“此电脑”图标：拉起文件管理器 */
void spawn_fm(void)
{
    spawn_prog("/bin/fm", "fm");
}

/* 点任务栏最右侧设置钮：拉起设置窗口 */
void spawn_settings(void)
{
    spawn_prog("/bin/settings", "settings");
}

/* 双 fork 拉起任意用户程序：中间进程退出断开父子关系，孙进程由 init 接管 */
void spawn_prog(const char *path, const char *name)
{
    long pid = fork();

    if (pid < 0)
    {
        log_failure("COMP", "fork %s failed\n", name);
        return;
    }
    if (pid == 0)
    {
        long pid2;
        int fd;

        /* 先关掉从 compositor 继承的全部 fd（只留标准输入输出）：
         * 否则每个子程序都攥着所有历史窗口的私有管道，
         * 不仅耗尽 FD_MAX，还让对端永远收不到 EOF。
         * 上限须覆盖内核 FD_MAX（256），不能只扫到 64。 */
        for (fd = 3; fd < 256; fd++)
            close(fd);
        pid2 = fork();
        if (pid2 < 0)
            exit(1);
        if (pid2 == 0)
        {
            char *const argv[] = {(char *)name, NULL};

            execve(path, argv, NULL);
            log_failure("COMP", "execve %s failed\n", path);
            exit(1);
        }
        exit(0); /* 中间进程退出，断开与 compositor 的父子关系 */
    }
    /* wait 回收中间进程（转瞬即逝，不久等） */
    log_success("COMP", "spawn wait pid=%ld\n", pid);
    {
        int st;

        wait(&st);
    }
    g_spawn_pending = 1;
    g_spawn_ttl = 400; /* 约 2s 内等 CREATE，超时则允许再点 */
    log_success("COMP", "spawn %s requested\n", name);
}

/* 用户点关闭钮：下发 CLOSE（尽力），撕掉窗口并重排，其余窗重画 */
void do_close(struct win *w)
{
    unsigned id;

    if (w == NULL)
        return;
    id = (unsigned)w->seq;
    log_success("COMP", "window %u close requested\n", id);
    g_btnwin = NULL;
    g_btnid = -1;
    g_dragwin = NULL;
    g_resizewin = NULL;
    g_resize_mode = -1;
    if (w->evtfd >= 0)
    {
        /* 先排空残留流式帧，再下发 CLOSE；teardown 时不再排空，
           否则 CLOSE 还没被对端读走就被自己抽掉，对端只见 EOF 会重连 */
        drain_evt_pipe_slot(id);
        evt_send_fd(w->evtfd, COMP_MSG_CLOSE, NULL, 0); /* 尽力通知 */
    }
    win_teardown(w, "closed", 0);
    /* 关掉的是焦点：把焦点给新的顶窗，再统一重排 */
    if (g_focus == NULL && g_nwin > 0)
    {
        struct win *top = g_z[g_nwin - 1];
        uint32_t one = 1;

        if (top != NULL)
        {
            top->focused = 1;
            g_focus = top;
            evt_send_on(top, COMP_MSG_FOCUS, &one, sizeof(one));
        }
    }
    layout_changed();
}

/* 与客户端握手：建 rendezvous 对（皆非阻塞，打开即返）；窗口等 CREATE 到达 */
int ipc_handshake(void)
{

    if (g_cmdfd >= 0)
        close(g_cmdfd);
    if (g_evtfd >= 0)
        close(g_evtfd);
    g_cmdfd = -1;
    g_evtfd = -1;
    g_nwin = 0;
    g_focus = NULL;
    g_dragwin = NULL;
    g_btnwin = NULL;
    g_btnid = -1;
    g_resizewin = NULL;
    g_resize_mode = -1;
    comp_reader_init(&g_cmdr);
    if (mkfifo(COMP_CMD_FIFO, 0) != 0 && errno != EEXIST)
    {
        log_failure("COMP", "mkfifo cmd failed\n");
        return -1;
    }
    if (mkfifo(COMP_EVT_FIFO, 0) != 0 && errno != EEXIST)
    {
        log_failure("COMP", "mkfifo evt failed\n");
        return -1;
    }
    g_cmdfd = (int)open(COMP_CMD_FIFO, O_RDONLY | O_NONBLOCK);
    if (g_cmdfd < 0)
    {
        log_failure("COMP", "open cmd failed\n");
        return -1;
    }
    g_evtfd = (int)open(COMP_EVT_FIFO, O_WRONLY | O_NONBLOCK);
    if (g_evtfd < 0)
    {
        log_failure("COMP", "open evt failed\n");
        close(g_cmdfd);
        g_cmdfd = -1;
        return -1;
    }
    g_dragwin = NULL;
    g_btnwin = NULL;
    g_btnid = -1;
    g_resizewin = NULL;
    g_resize_mode = -1;
    g_spawn_armed = 0;
    g_evt_drops = 0;
    g_focus = NULL; /* 等首个 CREATE 到达才算有焦点 */
    log_success("COMP", "waiting for client...\n");
    return 0;
}

/* rendezvous 轮询：只收 CREATE（其余忽略，EOF 常态静默）。返回 1 表示有活干 */
int ipc_poll_rendezvous(void)
{
    int busy = 0;
    int fr;
    uint8_t *payload = g_payload;
    comp_hdr_t *h = &g_cmdh;

    if (g_spawn_pending && g_spawn_ttl > 0 && --g_spawn_ttl == 0)
        g_spawn_pending = 0; /* 超时还没 CREATE，放行重点 */
    if (g_cmdfd < 0)
        return 0;
    for (;;)
    {
        errno = 0;
        fr = comp_reader_feed(&g_cmdr, g_cmdfd, h, payload,
                              sizeof(g_payload));
        if (fr == 0)
            break;
        if (fr < 0)
            break; /* 无写端常态：rendezvous 空闲，保持静默 */
        busy = 1;
        if (h->type == COMP_MSG_CREATE)
        {
            if (on_create(payload, h->len) != 0)
                log_failure("COMP", "CREATE failed\n");
        }
        /* 其余类型在 rendezvous 上忽略 */
    }
    return busy;
}

/* 各窗口私有对轮询：FILL/TEXT/DESTROY/MOVE_REQ；新窗 EOF 宽限。返回 1 表示有活干 */
int ipc_poll_privates(void)
{
    int busy = 0;
    comp_hdr_t *h = &g_cmdh;
    uint8_t *payload = g_payload;
    int fr;
    struct win *cw;
    struct win *nx;

    /* 按创建顺序轮询；先取 next 再服务（teardown 会释放当前窗） */
    for (cw = win_first(); cw != NULL; cw = nx)
    {
        nx = win_next(cw);
        if (cw->cmdfd < 0)
            continue;
        g_curw = cw;
        for (;;)
        {
            errno = 0;
            fr = comp_reader_feed(&cw->cmdr, cw->cmdfd, h, payload,
                                  sizeof(g_payload));
            if (fr == 0)
            {
                cw->eof_grace = 0;
                break;
            }
            if (fr < 0)
            {
                /* 无写端：刚分配的窗对端可能还在 ASSIGN→open 路上，
                   宽限 ~200 轮再判死刑；已建立连接的直接 teardown */
                if (cw->established || ++cw->eof_grace > 200)
                {
                    win_teardown(cw, "cmd EOF", 1);
                    refocus_top();
                    layout_changed();
                }
                break;
            }
            busy = 1;
            cw->established = 1;
            cw->eof_grace = 0;
            if (h->type == COMP_MSG_FILL)
                exec_fill(payload);
            else if (h->type == COMP_MSG_TEXT)
                exec_text(payload, h->len);
            else if (h->type == COMP_MSG_DESTROY)
            {
                win_teardown(cw, "DESTROY", 1);
                refocus_top();
                layout_changed();
                break;
            }
            else if (h->type == COMP_MSG_MOVE_REQ)
            {
                if (h->len >= 8)
                {
                    int mx = (int)((uint32_t)payload[0] |
                                   ((uint32_t)payload[1] << 8) |
                                   ((uint32_t)payload[2] << 16) |
                                   ((uint32_t)payload[3] << 24));
                    int my = (int)((uint32_t)payload[4] |
                                   ((uint32_t)payload[5] << 8) |
                                   ((uint32_t)payload[6] << 16) |
                                   ((uint32_t)payload[7] << 24));

                    move_window(cw, mx, my);
                }
            }
            /* CREATE 在私有对上非法：忽略 */
        }
        g_curw = NULL;
    }
    return busy;
}
