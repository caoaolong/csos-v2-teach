#include "comp.h"
#include "i18n.h"
#include <stdio.h>
#include <errno.h>
#include <unistd.h>
#include <string.h>

static int g_listenfd = -1;
#define COMP_MAX_PENDING 8
static int g_pending[COMP_MAX_PENDING] = {-1, -1, -1, -1, -1, -1, -1, -1};
static uint8_t g_payload[COMP_MAX_PAYLOAD];
static comp_hdr_t g_cmdh;
static uint8_t g_sendb[COMP_MAX_PAYLOAD + sizeof(comp_hdr_t)];

static int evt_send_fd(int fd, uint16_t type, const void *payload,
                       unsigned long len)
{
    int retries;
    int r;

    /* 逐帧/光标可丢；FRAME_DONE 必须让 composite_ack() 看到失败后重试，
     * 否则客户端会一直停在 g_frame_inflight=1，后续 EXPOSE/缩放不再重画。
     * 其余控制帧（ASSIGN/GEOM/EXPOSE/CLOSE）也只给很短的窗口：
     * 对端正常时一拍就能写入；对端已死时快速放弃，绝不能在这里
     * 用 sleep 把 compositor 主循环卡住（曾经是 500*2 tick ≈ 10s）。 */
    if (type == COMP_MSG_EVTS || type == COMP_MSG_CURSOR ||
        type == COMP_MSG_FRAME_DONE)
        retries = 0;
    else
        retries = 10;
    for (;;)
    {
        r = comp_try_send(fd, type, payload, len, g_sendb);
        if (r == 0)
            return 0;
        /* r==-2（对端暂无读者）在握手阶段是正常的：GEOM/ASSIGN 之后客户端才
         * 打开私有 evt 读端，但主循环的 pending 补发会兜底。 */
        if (retries-- <= 0)
        {
            g_desktop.event_drops++;
            return (type == COMP_MSG_EVTS || type == COMP_MSG_CURSOR) ? 0
                                                                       : -1;
        }
        sleep(2);
    }
}

int evt_send_on(cs_window_t *w, uint16_t type, const void *payload,
                unsigned long len)
{
    if (w == NULL || w->evtfd < 0)
        return -1;
    return evt_send_fd(w->evtfd, type, payload, len);
}

int forward_events(cs_window_t *w, const input_event_t *evs, long nev)
{
    return evt_send_on(w, COMP_MSG_EVTS, evs,
                       (unsigned long)(nev * (long)sizeof(input_event_t)));
}

/* 语言变化：非阻塞广播给所有窗口（客户端据此重绘本地化文本） */
void ipc_broadcast_locale(uint8_t lang)
{
    cs_window_t *w;

    for (w = win_first(); w != NULL; w = win_next(w))
    {
        if (w->evtfd >= 0)
            (void)comp_try_send(w->evtfd, COMP_MSG_LOCALE, &lang, 1, g_sendb);
    }
}

int send_cursor(cs_window_t *w)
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
            g_desktop.event_drops++;
            return 0;
        }
        if (r == -2)
            return 0; /* 对端已关闭：交给 cmd EOF/DESTROY 收尾，不误判为写失败 */
        return -1;
    }
}

void ipc_send_focus(cs_window_t *w, uint32_t on)
{
    if (w == NULL || w->evtfd < 0)
        return;
    (void)comp_try_send(w->evtfd, COMP_MSG_FOCUS, &on, sizeof(on), g_sendb);
}

/* 拖动/缩放/最大化/恢复期间只登记，不阻塞等待客户端消费；主循环用
 * 非阻塞方式补发，客户端慢或管道满时自动合并成最后一次几何。 */
int send_win_geom(cs_window_t *w)
{
    if (w == NULL)
        return -1;
    w->geom_pending = 1;
    w->expose_pending = 1;
    return 0;
}

/* 拖动/缩放期间只登记，不阻塞等待客户端消费；主循环用非阻塞方式补发，
 * 客户端慢或管道满时自动合并成最后一次几何。 */
int send_win_geom_move(cs_window_t *w)
{
    if (w == NULL)
        return -1;
    w->geom_pending = 1;
    return 0;
}

static int try_send_geom(cs_window_t *w)
{
    comp_win_t gw;
    int r;

    gw.x = w->win.x;
    gw.y = w->win.y;
    gw.w = w->win.w;
    gw.h = w->win.h;
    gw.scale = g_scale;
    r = comp_try_send(w->evtfd, COMP_MSG_WIN_GEOM, &gw, sizeof(gw), g_sendb);
    if (r == 0)
    {
        w->geom_pending = 0;
        return 0;
    }
    return r == -2 ? -2 : -1;
}

static int try_send_expose(cs_window_t *w)
{
    comp_rect_t dmg;
    int r;

    dmg.x = 0;
    dmg.y = 0;
    dmg.w = 0;
    dmg.h = 0;
    r = comp_try_send(w->evtfd, COMP_MSG_EXPOSE, &dmg, sizeof(dmg), g_sendb);
    if (r == 0)
    {
        w->expose_pending = 0;
        return 0;
    }
    return r == -2 ? -2 : -1;
}

void ipc_flush_geoms()
{
    cs_window_t *w;
    cs_window_t *nx;

    for (w = win_first(); w != NULL; w = nx)
    {
        nx = win_next(w);
        if (w->evtfd < 0)
            continue;
        if (w->geom_pending)
        {
            if (try_send_geom(w) != 0)
                continue;
            (void)send_cursor(w);
        }
        if (w->expose_pending)
            (void)try_send_expose(w);
    }
}

void composite_ack()
{
    cs_window_t *w;
    cs_window_t *nx;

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

static int on_create(const uint8_t *p, unsigned long len, int fd)
{
    uint32_t want_w;
    uint32_t want_h;
    uint32_t cw;
    uint32_t ch;
    uint32_t i;
    unsigned id;
    cs_window_t *w;
    uint32_t wid;

    if (fd < 0)
        return -1;
    w = win_new();
    if (w == NULL)
    {
        log_failure("COMP", "CREATE ignored (out of memory)\n");
        close(fd);
        return -1;
    }
    id = (unsigned)w->seq;
    /* 客户端连接本身就是命令+事件通道（全双工 socket） */
    w->cmdfd = fd;
    w->evtfd = fd;
    comp_reader_init(&w->cmdr);
    w->established = 0;
    w->eof_grace = 0;
    {
        /* ASSIGN 回显客户端 nonce：[win_id, cookie]，8 字节 */
        uint32_t ua[2];
        uint32_t cookie = 0;
        int ar;

        if (len >= 12)
            cookie = (uint32_t)p[8] | ((uint32_t)p[9] << 8) |
                     ((uint32_t)p[10] << 16) | ((uint32_t)p[11] << 24);
        wid = (uint32_t)id;
        ua[0] = wid;
        ua[1] = cookie;
        ar = evt_send_fd(fd, COMP_MSG_WIN_ASSIGN, ua, sizeof(ua));
        if (ar != 0)
        {
            log_failure("COMP", "ASSIGN failed\n");
            win_teardown(w, "ASSIGN failed");
            return -1;
        }
    }
    if (len < 8)
    {
        win_teardown(w, "bad CREATE");
        return -1;
    }
    want_w = (uint32_t)p[0] | ((uint32_t)p[1] << 8) |
             ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
    want_h = (uint32_t)p[4] | ((uint32_t)p[5] << 8) |
             ((uint32_t)p[6] << 16) | ((uint32_t)p[7] << 24);
    for (i = 0; i < 31 && i + 12 < len; i++)
    {
        char c = (char)p[12 + i];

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
    /* 窗口已经建起来了：清掉对应的"启动中"槽位，后续点击可以再开一个 */
    spawn_clear_by_title(w->title);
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
        off = (int)((unsigned)g_desktop.window_count * 48u) % 240 - 120;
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
        win_teardown(w, "buffer OOM");
        return -1;
    }
    win_focus_raise(w);
    log_success("COMP", "window %lu '%s' %ux%u scale %u (phys %umm)\n",
                w->seq, w->title, w->win.w, w->win.h, g_scale, g_phys_w_mm);
    /* 客户端可能还没打开 evt 读端；不在建窗路径阻塞等待，也不因此拆窗：
     * GEOM 未到客户端无法完成握手，用主循环的非阻塞补发保证必达。 */
    w->geom_pending = 1;
    w->expose_pending = 1;
    return 0;
}

void spawn_terminal(void)
{
    spawn_prog("/bin/terminal", "terminal", SPAWN_SLOT_TERMINAL);
}

void spawn_explorer(void)
{
    spawn_prog("/bin/explorer", "explorer", SPAWN_SLOT_EXPLORER);
}

void spawn_settings(void)
{
    spawn_prog("/bin/settings", "settings", SPAWN_SLOT_SETTINGS);
}

void spawn_notepad(void)
{
    spawn_prog("/bin/notepad", "notepad", SPAWN_SLOT_NOTEPAD);
}

/* 槽位 -> 程序名 / 窗口默认标题。客户端建窗时用的名字可能与 argv[0]
 * 不同，故两者都记下来做匹配。 */
static const struct
{
    const char *name;
    const char *title;
} g_spawn_slot_def[SPAWN_SLOT_N] = {
    {"explorer", "explorer"},
    {"terminal", "terminal"},
    {"settings", "settings"},
    {"notepad", "notepad"},
};

int spawn_busy(int slot, uint64_t now_ms)
{
    if (slot < 0 || slot >= SPAWN_SLOT_N)
        return 0;
    if ((g_desktop.spawn_pending & (1 << slot)) == 0)
        return 0;
    if (g_desktop.spawn_deadline[slot] != 0 && now_ms >= g_desktop.spawn_deadline[slot])
    {
        g_desktop.spawn_pending &= ~(1 << slot);
        g_desktop.spawn_deadline[slot] = 0;
        log_failure("COMP", "spawn %s timeout, no window\n",
                    g_spawn_slot_def[slot].name);
        return 0;
    }
    return 1;
}

void spawn_clear_by_title(const char *title)
{
    int i;

    if (title == NULL)
        return;
    for (i = 0; i < SPAWN_SLOT_N; i++)
    {
        if (g_spawn_slot_def[i].title[0] == title[0] &&
            strcmp(g_spawn_slot_def[i].title, title) == 0)
        {
            g_desktop.spawn_pending &= ~(1 << i);
            g_desktop.spawn_deadline[i] = 0;
            return;
        }
    }
}

static uint32_t g_spawn_req_id;
static int g_spawn_fd = -1;

static void spawn_disconnect()
{
    if (g_spawn_fd >= 0)
        close(g_spawn_fd);
    g_spawn_fd = -1;
}

static int spawn_connect()
{
    struct sockaddr_un addr;
    int tries;

    if (g_spawn_fd >= 0)
        return 0;
    g_spawn_fd = socket(AF_UNIX, SOCK_SEQPACKET | SOCK_NONBLOCK, 0);
    if (g_spawn_fd < 0)
        return -1;

    memset(&addr, 0, sizeof(addr));
    addr.sun_family = AF_UNIX;
    strncpy(addr.sun_path, COMP_SPAWN_SOCK, sizeof(addr.sun_path) - 1);
    for (tries = 0; tries < 600; tries++)
    {
        if (connect(g_spawn_fd, (const struct sockaddr *)&addr,
                    sizeof(addr)) == 0)
            return 0;
        sleep(50);
    }
    spawn_disconnect();
    return -1;
}

static int spawn_send(const void *buf, unsigned long len)
{
    int tries;

    if (spawn_connect() != 0)
        return -1;
    for (tries = 0; tries < 100; tries++)
    {
        long w;

        errno = 0;
        w = write(g_spawn_fd, buf, len);
        if (w == (long)len)
            return 0;
        if (w < 0 && errno == EAGAIN)
        {
            sleep(2);
            continue;
        }
        spawn_disconnect();
        return -1;
    }
    return -1;
}

void spawn_prog(const char *path, const char *name, int slot)
{
    spawn_req_t req;
    memset(&req, 0, sizeof(req));
    req.magic = COMP_SPAWN_MAGIC;
    req.version = COMP_SPAWN_VERSION;
    req.op = COMP_SPAWN_OP;
    req.req_id = ++g_spawn_req_id;
    strncpy(req.path, path, sizeof(req.path) - 1);
    strncpy(req.name, name, sizeof(req.name) - 1);
    if (spawn_send(&req, sizeof(req)) != 0)
    {
        log_failure("COMP", "spawn request write failed\n");
        return;
    }
    if (slot >= 0 && slot < SPAWN_SLOT_N)
    {
        g_desktop.spawn_pending |= 1 << slot;
        g_desktop.spawn_deadline[slot] = g_desktop.now_ms + SPAWN_TIMEOUT_MS;
    }
    log_success("COMP", "spawn %s requested\n", name);
}

/* 读取 init 的启动结果 */
void spawn_poll_resp()
{
    spawn_resp_t resp;

    if (g_spawn_fd < 0)
        return;
    for (;;)
    {
        long n;

        errno = 0;
        n = read(g_spawn_fd, &resp, sizeof(resp));
        if (n == 0)
        {
            spawn_disconnect();
            break;
        }
        if (n < 0)
        {
            if (errno != EAGAIN)
                spawn_disconnect();
            break;
        }
        if (n != (long)sizeof(resp) || resp.magic != COMP_SPAWN_MAGIC ||
            resp.version != COMP_SPAWN_VERSION || resp.op != COMP_SPAWN_OP)
            continue;
        if (resp.status != 0)
            log_failure("COMP", "spawn req %u failed status=%d\n",
                        (unsigned)resp.req_id, resp.status);
        else
            log_success("COMP", "spawn req %u pid=%d\n",
                        (unsigned)resp.req_id, (int)resp.pid);
    }
}

void do_close(cs_window_t *w)
{
    unsigned id;

    if (w == NULL)
        return;
    id = (unsigned)w->seq;
    log_success("COMP", "window %u close requested\n", id);
    g_desktop.button_window = NULL;
    g_desktop.button_id = -1;
    g_desktop.drag_window = NULL;
    g_desktop.resize_window = NULL;
    g_desktop.resize_mode = -1;
    if (w->evtfd >= 0)
    {
        (void)evt_send_fd(w->evtfd, COMP_MSG_CLOSE, NULL, 0);
    }
    win_teardown(w, "closed");
    if (g_desktop.focused_window == NULL && g_desktop.window_count > 0)
    {
        cs_window_t *top = g_desktop.z_order[g_desktop.window_count - 1];

        if (top != NULL)
        {
            top->focused = 1;
            g_desktop.focused_window = top;
            ipc_send_focus(top, 1);
        }
    }
    layout_changed();
}

int ipc_listen()
{
    struct sockaddr_un addr;
    int i;
    int rc;

    /* 重置全局窗口状态 */
    g_desktop.window_count = 0;
    g_desktop.focused_window = NULL;
    g_desktop.drag_window = NULL;
    g_desktop.button_window = NULL;
    g_desktop.button_id = -1;
    g_desktop.resize_window = NULL;
    g_desktop.resize_mode = -1;
    g_desktop.event_drops = 0;
    for (i = 0; i < COMP_MAX_PENDING; i++)
        g_pending[i] = -1;

    /* 初始化 socketpair */
    g_listenfd = socket(AF_UNIX, SOCK_SEQPACKET | SOCK_NONBLOCK, 0);
    if (g_listenfd < 0)
    {
        log_failure("COMP", "socket listen failed errno=%d\n", errno);
        return -1;
    }
    /* 绑定 socket */
    memset(&addr, 0, sizeof(addr));
    addr.sun_family = AF_UNIX;
    strncpy(addr.sun_path, COMP_SOCK, sizeof(addr.sun_path) - 1);
    rc = bind(g_listenfd, (const struct sockaddr *)&addr, sizeof(addr));
    if (rc != 0)
    {
        log_failure("COMP", "bind %s failed errno=%d\n", COMP_SOCK, errno);
        close(g_listenfd);
        g_listenfd = -1;
        return -1;
    }
    /* 监听 socket */
    rc = listen(g_listenfd, 8);
    if (rc != 0)
    {
        log_failure("COMP", "listen failed errno=%d\n", errno);
        close(g_listenfd);
        g_listenfd = -1;
        return -1;
    }
    log_success("COMP", "listening on %s\n", COMP_SOCK);
    return 0;
}

static int pending_slot()
{
    int i;

    for (i = 0; i < COMP_MAX_PENDING; i++)
    {
        if (g_pending[i] < 0)
            return i;
    }
    return -1;
}

int ipc_collect_poll_fds(int *fds, int max)
{
    int n = 0;
    int i;
    cs_window_t *w;

    if (fds == NULL || max <= 0)
        return 0;
    if (g_listenfd >= 0 && n < max)
        fds[n++] = g_listenfd;
    if (g_spawn_fd >= 0 && n < max)
        fds[n++] = g_spawn_fd;
    for (i = 0; i < COMP_MAX_PENDING && n < max; i++)
    {
        if (g_pending[i] >= 0)
            fds[n++] = g_pending[i];
    }
    for (w = win_first(); w != NULL && n < max; w = win_next(w))
    {
        if (w->cmdfd >= 0)
            fds[n++] = w->cmdfd;
    }
    return n;
}

int ipc_poll_accept()
{
    int busy = 0;
    int i;

    if (g_listenfd < 0)
        return 0;

    for (;;)
    {
        int fd = accept(g_listenfd);
        int slot;

        if (fd < 0)
            break;
        slot = pending_slot();
        if (slot < 0)
        {
            log_failure("COMP", "too many pending clients\n");
            close(fd);
            continue;
        }
        g_pending[slot] = fd;
        busy = 1;
    }

    for (i = 0; i < COMP_MAX_PENDING; i++)
    {
        int fd = g_pending[i];
        uint8_t *raw = g_payload;
        long n;

        if (fd < 0)
            continue;
        errno = 0;
        n = read(fd, raw, sizeof(g_payload));
        if (n == 0)
        {
            close(fd);
            g_pending[i] = -1;
            continue;
        }
        if (n < 0)
        {
            if (errno == EAGAIN)
                continue;
            close(fd);
            g_pending[i] = -1;
            continue;
        }
        busy = 1;
        g_pending[i] = -1;
        if (n < (long)sizeof(comp_hdr_t))
        {
            close(fd);
            continue;
        }
        g_cmdh.magic = (uint32_t)raw[0] | ((uint32_t)raw[1] << 8) |
                       ((uint32_t)raw[2] << 16) | ((uint32_t)raw[3] << 24);
        g_cmdh.type = (uint16_t)(raw[4] | ((uint16_t)raw[5] << 8));
        g_cmdh.len = (uint16_t)(raw[6] | ((uint16_t)raw[7] << 8));
        if (g_cmdh.magic != COMP_IPC_MAGIC ||
            g_cmdh.type != COMP_MSG_CREATE ||
            (long)g_cmdh.len > n - (long)sizeof(comp_hdr_t))
        {
            log_failure("COMP", "bad CREATE frame n=%ld\n", n);
            close(fd);
            continue;
        }
        if (on_create(raw + sizeof(comp_hdr_t), g_cmdh.len, fd) != 0)
            log_failure("COMP", "CREATE failed\n");
    }
    return busy;
}

#define COMP_PRIV_FRAME_BUDGET 64

int ipc_poll_privates()
{
    int busy = 0;
    comp_hdr_t *h = &g_cmdh;
    uint8_t *payload = g_payload;
    int fr;
    cs_window_t *cw;
    cs_window_t *nx;

    for (cw = win_first(); cw != NULL; cw = nx)
    {
        int budget = COMP_PRIV_FRAME_BUDGET;

        nx = win_next(cw);
        if (cw->cmdfd < 0)
            continue;
        g_desktop.current_window = cw;
        for (;;)
        {
            if (budget-- <= 0)
                break;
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
                if (cw->established || ++cw->eof_grace > 5000)
                {
                    win_teardown(cw, "cmd EOF");
                    refocus_top();
                    layout_changed();
                }
                break;
            }
            busy = 1;
            cw->established = 1;
            cw->eof_grace = 0;
            if (h->type == COMP_MSG_FRAME_BEGIN)
                cw->frame_open = 1;
            else if (h->type == COMP_MSG_FRAME_END)
                cw->frame_open = 0;
            else if (h->type == COMP_MSG_FILL)
                exec_fill(payload);
            else if (h->type == COMP_MSG_TEXT)
                exec_text(payload, h->len);
            else if (h->type == COMP_MSG_SCROLL_UP)
                exec_scroll(payload, h->len);
            else if (h->type == COMP_MSG_DESTROY)
            {
                /* 客户端主动退出：属于正常关闭，不该按失败上报 */
                win_teardown(cw, "closed");
                refocus_top();
                layout_changed();
                break;
            }
            else if (h->type == COMP_MSG_WIN_CURSOR)
            {
                if (h->len >= 1 && payload[0] < COMP_CURSOR_COUNT)
                {
                    cw->cursor_hint = payload[0];
                    if (hit_top(g_cx, g_cy) == cw)
                        cursor_update();
                }
            }
            else if (h->type == COMP_MSG_SET_LOCALE)
            {
                if (h->len >= 1 && payload[0] <= 1)
                    comp_set_language((int)payload[0]);
            }
            else if (h->type == COMP_MSG_SET_TIMEZONE)
            {
                if (h->len >= 4)
                {
                    int minutes = (int)((uint32_t)payload[0] |
                                        ((uint32_t)payload[1] << 8) |
                                        ((uint32_t)payload[2] << 16) |
                                        ((uint32_t)payload[3] << 24));

                    comp_set_timezone(minutes);
                }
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
        }
        g_desktop.current_window = NULL;
    }
    return busy;
}
