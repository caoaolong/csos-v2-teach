#include "comp.h"
#include <stdio.h>
#include <errno.h>
#include <unistd.h>
#include <string.h>

static int g_cmdfd = -1;
static int g_evtfd = -1;
static comp_reader_t g_cmdr;
static uint8_t g_payload[COMP_MAX_PAYLOAD];
static comp_hdr_t g_cmdh;
static uint8_t g_sendb[COMP_MAX_PAYLOAD + sizeof(comp_hdr_t)];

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
        /* r==-2（对端暂无读者）在握手阶段是正常的：GEOM/ASSIGN 之后客户端才
         * 打开私有 evt 读端，所以这里继续重试，不能立即判失败。 */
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

int evt_send_on(struct win *w, uint16_t type, const void *payload,
                unsigned long len)
{
    if (w == NULL || w->evtfd < 0)
        return -1;
    return evt_send_fd(w->evtfd, type, payload, len);
}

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
            g_evt_drops++;
            return 0;
        }
        if (r == -2)
            return 0; /* 对端已关闭：交给 cmd EOF/DESTROY 收尾，不误判为写失败 */
        return -1;
    }
}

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
    return send_cursor(w);
}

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
    id = (unsigned)w->seq;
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
    {
        /* ASSIGN 回显客户端 nonce：[win_id, cookie]，8 字节 */
        uint32_t ua[2];
        uint32_t cookie = 0;
        char hs[64];
        int hsfd = -1;
        int ar;

        hs[0] = '\0';
        if (len >= 12)
        {
            unsigned long off = 12;
            unsigned long k = 0;

            cookie = (uint32_t)p[8] | ((uint32_t)p[9] << 8) |
                     ((uint32_t)p[10] << 16) | ((uint32_t)p[11] << 24);
            while (off < len && p[off] != 0)
                off++;
            if (off < len)
            {
                off++;
                while (off < len && p[off] != 0 && k + 1 < sizeof(hs))
                    hs[k++] = (char)p[off++];
                hs[k] = '\0';
            }
        }
        if (hs[0] == '/')
            hsfd = (int)open(hs, O_WRONLY | O_NONBLOCK);
        wid = (uint32_t)id;
        ua[0] = wid;
        ua[1] = cookie;
        ar = hsfd >= 0
                 ? evt_send_fd(hsfd, COMP_MSG_WIN_ASSIGN, ua, sizeof(ua))
                 : evt_send_fd(g_evtfd, COMP_MSG_WIN_ASSIGN, ua, sizeof(ua));
        if (hsfd >= 0)
            close(hsfd);
        if (ar != 0)
        {
            log_failure("COMP", "ASSIGN failed\n");
            win_teardown(w, "ASSIGN failed", 0);
            return -1;
        }
    }
    if (len < 8)
        return -1;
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
    win_focus_raise(w);
    log_success("COMP", "window %lu '%s' %ux%u scale %u (phys %umm)\n",
                w->seq, w->title, w->win.w, w->win.h, g_scale, g_phys_w_mm);
    if (send_win_geom(w) != 0)
    {
        win_teardown(w, "GEOM failed", 1);
        return -1;
    }
    return 0;
}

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

void spawn_term(void)
{
    spawn_prog("/bin/term", "term", SPAWN_SLOT_TERM);
}

void spawn_fm(void)
{
    spawn_prog("/bin/fm", "fm", SPAWN_SLOT_FM);
}

void spawn_settings(void)
{
    spawn_prog("/bin/settings", "settings", SPAWN_SLOT_SETTINGS);
}

/* 槽位 -> 程序名 / 窗口默认标题。客户端建窗时用的名字可能与 argv[0]
 * 不同（fm 的标题是 "files"），故两者都记下来做匹配。 */
static const struct
{
    const char *name;
    const char *title;
} g_spawn_slot_def[SPAWN_SLOT_N] = {
    {"fm", "files"},
    {"term", "term"},
    {"settings", "settings"},
};

int spawn_busy(int slot, uint64_t now_ms)
{
    if (slot < 0 || slot >= SPAWN_SLOT_N)
        return 0;
    if ((g_spawn_pending & (1 << slot)) == 0)
        return 0;
    if (g_spawn_deadline[slot] != 0 && now_ms >= g_spawn_deadline[slot])
    {
        g_spawn_pending &= ~(1 << slot);
        g_spawn_deadline[slot] = 0;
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
            g_spawn_pending &= ~(1 << i);
            g_spawn_deadline[i] = 0;
            return;
        }
    }
}

static int g_spawnfd = -1;

void spawn_prog(const char *path, const char *name, int slot)
{
    spawn_req_t req;
    unsigned long off = 0;

    /* 只投递启动请求，实际 fork+exec 由 init 统一执行：init 体积小、fork 便宜，
       compositor 不再背双 fork 全量克隆自身地址空间的成本（通道由 init
       在拉起 compositor 之前建好，见 init.c 的 SPAWN_FIFO 服务）。 */
    if (g_spawnfd < 0)
    {
        g_spawnfd = (int)open(SPAWN_FIFO, O_WRONLY);
        if (g_spawnfd < 0)
        {
            log_failure("COMP", "open spawn fifo failed\n");
            return;
        }
    }
    memset(&req, 0, sizeof(req));
    strncpy(req.path, path, sizeof(req.path) - 1);
    strncpy(req.name, name, sizeof(req.name) - 1);
    while (off < sizeof(req))
    {
        long w = write(g_spawnfd, (const char *)&req + off, sizeof(req) - off);

        if (w <= 0)
        {
            log_failure("COMP", "spawn request write failed\n");
            close(g_spawnfd);
            g_spawnfd = -1;
            return;
        }
        off += (unsigned long)w;
    }
    if (slot >= 0 && slot < SPAWN_SLOT_N)
    {
        g_spawn_pending |= 1 << slot;
        g_spawn_deadline[slot] = g_now_ms + SPAWN_TIMEOUT_MS;
    }
    log_success("COMP", "spawn %s requested\n", name);
}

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
        drain_evt_pipe_slot(id);
        evt_send_fd(w->evtfd, COMP_MSG_CLOSE, NULL, 0);
    }
    win_teardown(w, "closed", 0);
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
    g_evt_drops = 0;
    g_focus = NULL;
    log_success("COMP", "waiting for client...\n");
    return 0;
}

int ipc_poll_rendezvous(void)
{
    int busy = 0;
    int fr;
    uint8_t *payload = g_payload;
    comp_hdr_t *h = &g_cmdh;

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
            break;
        busy = 1;
        if (h->type == COMP_MSG_CREATE)
        {
            if (on_create(payload, h->len) != 0)
                log_failure("COMP", "CREATE failed\n");
        }
    }
    return busy;
}

int ipc_poll_privates(void)
{
    int busy = 0;
    comp_hdr_t *h = &g_cmdh;
    uint8_t *payload = g_payload;
    int fr;
    struct win *cw;
    struct win *nx;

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
                /* 客户端主动退出：属于正常关闭，不该按失败上报 */
                win_teardown(cw, "closed", 1);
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
        g_curw = NULL;
    }
    return busy;
}
