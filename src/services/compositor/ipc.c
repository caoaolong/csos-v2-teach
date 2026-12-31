#include "comp.h"
#include "i18n.h"
#include <stdio.h>
#include <errno.h>
#include <unistd.h>
#include <string.h>

static int evt_send_fd(cs_ipc_t *self, int fd, uint16_t type,
                       const void *payload, unsigned long len)
{
    int retries;
    int r;

    if (type == COMP_MSG_EVTS || type == COMP_MSG_CURSOR ||
        type == COMP_MSG_FRAME_DONE)
        retries = 0;
    else
        retries = 10;
    for (;;)
    {
        r = comp_try_send(fd, type, payload, len, self->sendb);
        if (r == 0)
            return 0;
        if (retries-- <= 0)
        {
            self->owner->desktop.event_drops++;
            return (type == COMP_MSG_EVTS || type == COMP_MSG_CURSOR) ? 0
                                                                      : -1;
        }
        sleep(2);
    }
}

int evt_send_on(cs_window_t *w, uint16_t type, const void *payload,
                unsigned long len)
{
    cs_ipc_t *ipc = &g_compositor.ipc;

    if (w == NULL || w->evtfd < 0)
        return -1;
    return evt_send_fd(ipc, w->evtfd, type, payload, len);
}

int forward_events(cs_window_t *w, const input_event_t *evs, long nev)
{
    return evt_send_on(w, COMP_MSG_EVTS, evs,
                       (unsigned long)(nev * (long)sizeof(input_event_t)));
}

/* 语言变化：非阻塞广播给所有窗口（客户端据此重绘本地化文本） */
static void ipc_broadcast_locale(cs_ipc_t *self, uint8_t lang)
{
    cs_window_t *w;

    for (w = g_compositor.desktop.first_window(&g_compositor.desktop); w != NULL; w = g_compositor.desktop.next_window(&g_compositor.desktop, w))
    {
        if (w->evtfd >= 0)
            (void)comp_try_send(w->evtfd, COMP_MSG_LOCALE, &lang, 1, self->sendb);
    }
}

int send_cursor(cs_window_t *w)
{
    cs_ipc_t *ipc = &g_compositor.ipc;
    comp_cursor_t c;

    if (w == NULL)
        return 0;
    if (w->cursor_sent && w->sent_cx == g_compositor.renderer.cx && w->sent_cy == g_compositor.renderer.cy)
        return 0;
    c.x = g_compositor.renderer.cx;
    c.y = g_compositor.renderer.cy;
    {
        int r = comp_try_send(w->evtfd, COMP_MSG_CURSOR, &c, sizeof(c),
                              ipc->sendb);

        if (r == 0)
        {
            w->sent_cx = g_compositor.renderer.cx;
            w->sent_cy = g_compositor.renderer.cy;
            w->cursor_sent = 1;
            return 0;
        }
        if (r > 0)
        {
            g_compositor.desktop.event_drops++;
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
    (void)comp_try_send(w->evtfd, COMP_MSG_FOCUS, &on, sizeof(on), g_compositor.ipc.sendb);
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

static int try_send_geom(cs_ipc_t *self, cs_window_t *w)
{
    comp_win_t gw;
    int r;

    gw.x = w->win.x;
    gw.y = w->win.y;
    gw.w = w->win.w;
    gw.h = w->win.h;
    gw.scale = g_compositor.renderer.scale;
    r = comp_try_send(w->evtfd, COMP_MSG_WIN_GEOM, &gw, sizeof(gw), self->sendb);
    if (r == 0)
    {
        w->geom_pending = 0;
        return 0;
    }
    return r == -2 ? -2 : -1;
}

static int try_send_expose(cs_ipc_t *self, cs_window_t *w)
{
    comp_rect_t dmg;
    int r;

    dmg.x = 0;
    dmg.y = 0;
    dmg.w = 0;
    dmg.h = 0;
    r = comp_try_send(w->evtfd, COMP_MSG_EXPOSE, &dmg, sizeof(dmg), self->sendb);
    if (r == 0)
    {
        w->expose_pending = 0;
        return 0;
    }
    return r == -2 ? -2 : -1;
}

static void ipc_flush_geoms(cs_ipc_t *self)
{
    cs_window_t *w;
    cs_window_t *nx;

    for (w = g_compositor.desktop.first_window(&g_compositor.desktop); w != NULL; w = nx)
    {
        nx = g_compositor.desktop.next_window(&g_compositor.desktop, w);
        if (w->evtfd < 0)
            continue;
        if (w->geom_pending)
        {
            if (try_send_geom(self, w) != 0)
                continue;
            (void)send_cursor(w);
        }
        if (w->expose_pending)
            (void)try_send_expose(self, w);
    }
}

static void composite_ack(cs_ipc_t *self)
{
    cs_window_t *w;
    cs_window_t *nx;

    for (w = g_compositor.desktop.first_window(&g_compositor.desktop); w != NULL; w = nx)
    {
        uint32_t seq;

        nx = g_compositor.desktop.next_window(&g_compositor.desktop, w);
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

static int on_create(cs_ipc_t *self, const uint8_t *p, unsigned long len,
                     int fd)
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
    w = g_compositor.desktop.new_window(&g_compositor.desktop);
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
        ar = evt_send_fd(self, fd, COMP_MSG_WIN_ASSIGN, ua, sizeof(ua));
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
    self->spawn_clear_by_title(self, w->title);
    {
        uint32_t dh = g_compositor.renderer.height > g_compositor.taskbar.height(&g_compositor.taskbar) ? g_compositor.renderer.height - g_compositor.taskbar.height(&g_compositor.taskbar)
                                                                                                        : g_compositor.renderer.height;
        int off;
        int cx0;
        int cy0;

        cw = want_w != 0 ? want_w : g_compositor.renderer.width * 3 / 4;
        ch = want_h != 0 ? want_h : dh * 3 / 4;
        if (cw > g_compositor.renderer.width)
            cw = g_compositor.renderer.width;
        if (ch > dh)
            ch = dh;
        w->frame.w = cw + 2 * COMP_BORDER;
        w->frame.h = ch + 2 * COMP_BORDER + g_compositor.renderer.title_h(&g_compositor.renderer);
        if (w->frame.w > g_compositor.renderer.width)
            w->frame.w = g_compositor.renderer.width;
        if (w->frame.h > dh)
            w->frame.h = dh;
        off = (int)((unsigned)g_compositor.desktop.window_count * 48u) % 240 - 120;
        cx0 = (int)((g_compositor.renderer.width - w->frame.w) / 2) + off;
        cy0 = (int)((dh - w->frame.h) / 2) + off;
        if (cx0 < 0)
            cx0 = 0;
        if (cy0 < 0)
            cy0 = 0;
        if ((uint32_t)cx0 + w->frame.w > g_compositor.renderer.width)
            cx0 = (int)(g_compositor.renderer.width - w->frame.w);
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
    g_compositor.desktop.focus_raise(&g_compositor.desktop, w);
    log_success("COMP", "window %lu '%s' %ux%u scale %u (phys %umm)\n",
                w->seq, w->title, w->win.w, w->win.h, g_compositor.renderer.scale, g_compositor.renderer.phys_w_mm);
    /* 客户端可能还没打开 evt 读端；不在建窗路径阻塞等待，也不因此拆窗：
     * GEOM 未到客户端无法完成握手，用主循环的非阻塞补发保证必达。 */
    w->geom_pending = 1;
    w->expose_pending = 1;
    return 0;
}

static void spawn_prog(cs_ipc_t *self, const char *path, const char *name,
                       int slot);

static void spawn_terminal(cs_ipc_t *self)
{
    spawn_prog(self, "/bin/terminal", "terminal", SPAWN_SLOT_TERMINAL);
}

static void spawn_explorer(cs_ipc_t *self)
{
    spawn_prog(self, "/bin/explorer", "explorer", SPAWN_SLOT_EXPLORER);
}

static void spawn_settings(cs_ipc_t *self)
{
    spawn_prog(self, "/bin/settings", "settings", SPAWN_SLOT_SETTINGS);
}

static void spawn_notepad(cs_ipc_t *self)
{
    spawn_prog(self, "/bin/notepad", "notepad", SPAWN_SLOT_NOTEPAD);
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

static int spawn_busy(cs_ipc_t *self, int slot, uint64_t now_ms)
{
    cs_desktop_t *d = &self->owner->desktop;

    if (slot < 0 || slot >= SPAWN_SLOT_N)
        return 0;
    if ((d->spawn_pending & (1 << slot)) == 0)
        return 0;
    if (d->spawn_deadline[slot] != 0 && now_ms >= d->spawn_deadline[slot])
    {
        d->spawn_pending &= ~(1 << slot);
        d->spawn_deadline[slot] = 0;
        log_failure("COMP", "spawn %s timeout, no window\n",
                    g_spawn_slot_def[slot].name);
        return 0;
    }
    return 1;
}

static void spawn_clear_by_title(cs_ipc_t *self, const char *title)
{
    cs_desktop_t *d = &self->owner->desktop;
    int i;

    if (title == NULL)
        return;
    for (i = 0; i < SPAWN_SLOT_N; i++)
    {
        if (g_spawn_slot_def[i].title[0] == title[0] &&
            strcmp(g_spawn_slot_def[i].title, title) == 0)
        {
            d->spawn_pending &= ~(1 << i);
            d->spawn_deadline[i] = 0;
            return;
        }
    }
}

static void spawn_disconnect(cs_ipc_t *self)
{
    if (self->spawn_fd >= 0)
        close(self->spawn_fd);
    self->spawn_fd = -1;
}

static int spawn_connect(cs_ipc_t *self)
{
    struct sockaddr_un addr;
    int tries;

    if (self->spawn_fd >= 0)
        return 0;
    self->spawn_fd = socket(AF_UNIX, SOCK_SEQPACKET | SOCK_NONBLOCK, 0);
    if (self->spawn_fd < 0)
        return -1;

    memset(&addr, 0, sizeof(addr));
    addr.sun_family = AF_UNIX;
    strncpy(addr.sun_path, COMP_SPAWN_SOCK, sizeof(addr.sun_path) - 1);
    for (tries = 0; tries < 600; tries++)
    {
        if (connect(self->spawn_fd, (const struct sockaddr *)&addr,
                    sizeof(addr)) == 0)
            return 0;
        sleep(50);
    }
    spawn_disconnect(self);
    return -1;
}

static int spawn_send(cs_ipc_t *self, const void *buf, unsigned long len)
{
    int tries;

    if (spawn_connect(self) != 0)
        return -1;
    for (tries = 0; tries < 100; tries++)
    {
        long w;

        errno = 0;
        w = write(self->spawn_fd, buf, len);
        if (w == (long)len)
            return 0;
        if (w < 0 && errno == EAGAIN)
        {
            sleep(2);
            continue;
        }
        spawn_disconnect(self);
        return -1;
    }
    return -1;
}

static void spawn_prog(cs_ipc_t *self, const char *path, const char *name,
                       int slot)
{
    cs_desktop_t *d = &self->owner->desktop;
    spawn_req_t req;
    memset(&req, 0, sizeof(req));
    req.magic = COMP_SPAWN_MAGIC;
    req.version = COMP_SPAWN_VERSION;
    req.op = COMP_SPAWN_OP;
    req.req_id = ++self->spawn_req_id;
    strncpy(req.path, path, sizeof(req.path) - 1);
    strncpy(req.name, name, sizeof(req.name) - 1);
    if (self->owner->login.has_current)
    {
        req.uid = self->owner->login.current_uid;
        req.gid = self->owner->login.current_gid;
        strncpy(req.user, self->owner->login.current_name,
                sizeof(req.user) - 1);
    }
    if (spawn_send(self, &req, sizeof(req)) != 0)
    {
        log_failure("COMP", "spawn request write failed\n");
        return;
    }
    if (slot >= 0 && slot < SPAWN_SLOT_N)
    {
        d->spawn_pending |= 1 << slot;
        d->spawn_deadline[slot] = d->now_ms + SPAWN_TIMEOUT_MS;
    }
    log_success("COMP", "spawn %s requested\n", name);
}

/* ?? init ????? */
static void spawn_poll_resp(cs_ipc_t *self)
{
    spawn_resp_t resp;

    if (self->spawn_fd < 0)
        return;
    for (;;)
    {
        long n;

        errno = 0;
        n = read(self->spawn_fd, &resp, sizeof(resp));
        if (n == 0)
        {
            spawn_disconnect(self);
            break;
        }
        if (n < 0)
        {
            if (errno != EAGAIN)
                spawn_disconnect(self);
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
    g_compositor.desktop.button_window = NULL;
    g_compositor.desktop.button_id = -1;
    g_compositor.desktop.drag_window = NULL;
    g_compositor.desktop.resize_window = NULL;
    g_compositor.desktop.resize_mode = -1;
    if (w->evtfd >= 0)
    {
        (void)evt_send_fd(&g_compositor.ipc, w->evtfd, COMP_MSG_CLOSE, NULL, 0);
    }
    win_teardown(w, "closed");
    if (g_compositor.desktop.focused_window == NULL && g_compositor.desktop.window_count > 0)
    {
        cs_window_t *top = g_compositor.desktop.z_order[g_compositor.desktop.window_count - 1];

        if (top != NULL)
        {
            top->focused = 1;
            g_compositor.desktop.focused_window = top;
            ipc_send_focus(top, 1);
        }
    }
    layout_changed();
}

static int ipc_listen(cs_ipc_t *self)
{
    struct sockaddr_un addr;
    int i;
    int rc;

    /* 重置全局窗口状态 */
    g_compositor.desktop.window_count = 0;
    g_compositor.desktop.focused_window = NULL;
    g_compositor.desktop.drag_window = NULL;
    g_compositor.desktop.button_window = NULL;
    g_compositor.desktop.button_id = -1;
    g_compositor.desktop.resize_window = NULL;
    g_compositor.desktop.resize_mode = -1;
    g_compositor.desktop.event_drops = 0;
    for (i = 0; i < COMP_IPC_MAX_PENDING; i++)
        self->pending[i] = -1;

    /* 初始化 socketpair */
    self->listen_fd = socket(AF_UNIX, SOCK_SEQPACKET | SOCK_NONBLOCK, 0);
    if (self->listen_fd < 0)
    {
        log_failure("COMP", "socket listen failed errno=%d\n", errno);
        return -1;
    }
    /* 绑定 socket */
    memset(&addr, 0, sizeof(addr));
    addr.sun_family = AF_UNIX;
    strncpy(addr.sun_path, COMP_SOCK, sizeof(addr.sun_path) - 1);
    rc = bind(self->listen_fd, (const struct sockaddr *)&addr, sizeof(addr));
    if (rc != 0)
    {
        log_failure("COMP", "bind %s failed errno=%d\n", COMP_SOCK, errno);
        close(self->listen_fd);
        self->listen_fd = -1;
        return -1;
    }
    /* 监听 socket */
    rc = listen(self->listen_fd, 8);
    if (rc != 0)
    {
        log_failure("COMP", "listen failed errno=%d\n", errno);
        close(self->listen_fd);
        self->listen_fd = -1;
        return -1;
    }
    log_success("COMP", "listening on %s\n", COMP_SOCK);
    return 0;
}

static int pending_slot(cs_ipc_t *self)
{
    int i;

    for (i = 0; i < COMP_IPC_MAX_PENDING; i++)
    {
        if (self->pending[i] < 0)
            return i;
    }
    return -1;
}

static int ipc_collect_poll_fds(cs_ipc_t *self, int *fds, int max)
{
    int n = 0;
    int i;
    cs_window_t *w;

    if (fds == NULL || max <= 0)
        return 0;
    if (self->listen_fd >= 0 && n < max)
        fds[n++] = self->listen_fd;
    if (self->spawn_fd >= 0 && n < max)
        fds[n++] = self->spawn_fd;
    for (i = 0; i < COMP_IPC_MAX_PENDING && n < max; i++)
    {
        if (self->pending[i] >= 0)
            fds[n++] = self->pending[i];
    }
    for (w = g_compositor.desktop.first_window(&g_compositor.desktop); w != NULL && n < max; w = g_compositor.desktop.next_window(&g_compositor.desktop, w))
    {
        if (w->cmdfd >= 0)
            fds[n++] = w->cmdfd;
    }
    return n;
}

static int ipc_poll_accept(cs_ipc_t *self)
{
    int busy = 0;
    int i;

    if (self->listen_fd < 0)
        return 0;

    for (;;)
    {
        int fd = accept(self->listen_fd, NULL, NULL);
        int slot;

        if (fd < 0)
            break;
        slot = pending_slot(self);
        if (slot < 0)
        {
            log_failure("COMP", "too many pending clients\n");
            close(fd);
            continue;
        }
        self->pending[slot] = fd;
        busy = 1;
    }

    for (i = 0; i < COMP_IPC_MAX_PENDING; i++)
    {
        int fd = self->pending[i];
        uint8_t *raw = self->payload;
        long n;

        if (fd < 0)
            continue;
        errno = 0;
        n = read(fd, raw, sizeof(self->payload));
        if (n == 0)
        {
            close(fd);
            self->pending[i] = -1;
            continue;
        }
        if (n < 0)
        {
            if (errno == EAGAIN)
                continue;
            close(fd);
            self->pending[i] = -1;
            continue;
        }
        busy = 1;
        self->pending[i] = -1;
        if (n < (long)sizeof(comp_hdr_t))
        {
            close(fd);
            continue;
        }
        self->cmdh.magic = (uint32_t)raw[0] | ((uint32_t)raw[1] << 8) |
                       ((uint32_t)raw[2] << 16) | ((uint32_t)raw[3] << 24);
        self->cmdh.type = (uint16_t)(raw[4] | ((uint16_t)raw[5] << 8));
        self->cmdh.len = (uint16_t)(raw[6] | ((uint16_t)raw[7] << 8));
        if (self->cmdh.magic != COMP_IPC_MAGIC ||
            self->cmdh.type != COMP_MSG_CREATE ||
            (long)self->cmdh.len > n - (long)sizeof(comp_hdr_t))
        {
            log_failure("COMP", "bad CREATE frame n=%ld\n", n);
            close(fd);
            continue;
        }
        if (on_create(self, raw + sizeof(comp_hdr_t), self->cmdh.len, fd) != 0)
            log_failure("COMP", "CREATE failed\n");
    }
    return busy;
}

#define COMP_PRIV_FRAME_BUDGET 64

static int ipc_poll_privates(cs_ipc_t *self)
{
    int busy = 0;
    comp_hdr_t *h = &self->cmdh;
    uint8_t *payload = self->payload;
    int fr;
    cs_window_t *cw;
    cs_window_t *nx;

    for (cw = g_compositor.desktop.first_window(&g_compositor.desktop); cw != NULL; cw = nx)
    {
        int budget = COMP_PRIV_FRAME_BUDGET;

        nx = g_compositor.desktop.next_window(&g_compositor.desktop, cw);
        if (cw->cmdfd < 0)
            continue;
        g_compositor.desktop.current_window = cw;
        for (;;)
        {
            if (budget-- <= 0)
                break;
            errno = 0;
            fr = comp_reader_feed(&cw->cmdr, cw->cmdfd, h, payload,
                                  sizeof(self->payload));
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
                    g_compositor.desktop.refocus_top(&g_compositor.desktop);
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
                g_compositor.desktop.refocus_top(&g_compositor.desktop);
                layout_changed();
                break;
            }
            else if (h->type == COMP_MSG_WIN_CURSOR)
            {
                if (h->len >= 1 && payload[0] < COMP_CURSOR_COUNT)
                {
                    cw->cursor_hint = payload[0];
                    if (g_compositor.desktop.hit_test(&g_compositor.desktop, g_compositor.renderer.cx, g_compositor.renderer.cy) == cw)
                        g_compositor.cursor.update(&g_compositor.cursor);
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

                    g_compositor.taskbar.set_timezone(&g_compositor.taskbar, minutes);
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
        g_compositor.desktop.current_window = NULL;
    }
    return busy;
}

void cs_ipc_init(cs_ipc_t *self, cs_compositor_t *owner)
{
    int i;

    if (self == NULL)
        return;
    memset(self, 0, sizeof(*self));
    self->owner = owner;
    self->listen_fd = -1;
    self->spawn_fd = -1;
    for (i = 0; i < COMP_IPC_MAX_PENDING; i++)
        self->pending[i] = -1;

    self->listen = ipc_listen;
    self->collect_poll_fds = ipc_collect_poll_fds;
    self->poll_accept = ipc_poll_accept;
    self->poll_privates = ipc_poll_privates;
    self->flush_geoms = ipc_flush_geoms;
    self->composite_ack = composite_ack;
    self->broadcast_locale = ipc_broadcast_locale;
    self->spawn_prog = spawn_prog;
    self->spawn_terminal = spawn_terminal;
    self->spawn_explorer = spawn_explorer;
    self->spawn_settings = spawn_settings;
    self->spawn_notepad = spawn_notepad;
    self->spawn_busy = spawn_busy;
    self->spawn_clear_by_title = spawn_clear_by_title;
    self->spawn_poll_resp = spawn_poll_resp;
}
