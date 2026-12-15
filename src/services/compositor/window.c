#include "comp.h"
#include "frame.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

/* 窗口创建顺序链表 */
static struct win *g_whead = NULL;
static struct win *g_wtail = NULL;

/* 窗口叠放顺序的动态数组 */
struct win **g_z = NULL;
/* 窗口叠放顺序数组当前容量 */
static int g_zcap;

/* 当前窗口数量 */
int g_nwin;
/* 当前焦点窗口 */
struct win *g_focus = NULL;

/* 鼠标按键状态位 */
uint32_t g_mbuttons;

/* 正在拖动标题栏的窗口 */
struct win *g_dragwin = NULL;
/* 标题栏按钮按下时所属窗口 */
struct win *g_btnwin = NULL;

int g_btnid = -1;               /* 按下的标题栏按钮：CAP_MIN/MAX/CLOSE；-1=无 */
struct win *g_resizewin = NULL; /* 正在缩放的窗口 */
int g_resize_mode = -1;         /* 缩放命中的边/角 FRAME_HIT_*；-1=无 */

bool g_settings_armed;                   /* 任务栏设置按钮已按下，等待释放触发启动 */
int g_spawn_pending;                     /* SPAWN_SLOT_* 位图：各程序是否正在启动中 */
uint64_t g_spawn_deadline[SPAWN_SLOT_N]; /* 各启动槽的超时时刻（事件时间） */
uint64_t g_now_ms;                       /* 最近一次输入事件的时间戳 */

int g_drag_ox; /* 拖动起点：光标相对窗口 frame 原点的 x 偏移 */
int g_drag_oy; /* 拖动起点：光标相对窗口 frame 原点的 y 偏移 */

unsigned long g_evt_drops;  /* 累计丢弃的非关键事件/几何帧数（诊断） */
unsigned long g_layout_gen; /* 布局代际：z 序/位置/大小变化时递增，输入层据此判断本轮是否已重排 */
struct win *g_curw;         /* 当前正在处理的窗口：exec_fill/exec_text 用它裁剪 */

static unsigned long g_win_seq; /* 窗口序号：win_new 时递增，作为稳定 id（任务栏/日志） */

struct win *win_first(void)
{
    return g_whead;
}

struct win *win_next(struct win *w)
{
    return w != NULL ? w->tnext : NULL;
}

static int z_grow(void)
{
    int ncap = g_zcap != 0 ? g_zcap * 2 : 8;
    struct win **nz;

    if (g_nwin < g_zcap)
        return 0;
    nz = (struct win **)realloc(g_z, (unsigned long)ncap * sizeof(*nz));
    if (nz == NULL)
        return -1;
    g_z = nz;
    g_zcap = ncap;
    return 0;
}

static void tlist_append(struct win *w)
{
    w->tnext = NULL;
    w->tprev = g_wtail;
    if (g_wtail != NULL)
        g_wtail->tnext = w;
    else
        g_whead = w;
    g_wtail = w;
}

static void tlist_remove(struct win *w)
{
    if (w->tprev != NULL)
        w->tprev->tnext = w->tnext;
    else
        g_whead = w->tnext;
    if (w->tnext != NULL)
        w->tnext->tprev = w->tprev;
    else
        g_wtail = w->tprev;
    w->tnext = NULL;
    w->tprev = NULL;
}

struct win *win_new(void)
{
    struct win *w = (struct win *)malloc(sizeof(*w));

    if (w == NULL)
        return NULL;
    w->focused = 0;
    w->seq = ++g_win_seq;
    w->minimized = 0;
    w->maximized = 0;
    w->cmdfd = -1;
    w->evtfd = -1;
    w->established = 0;
    w->eof_grace = 0;
    w->cursor_sent = 0;
    w->cursor_hint = 0xFF;
    w->tnext = NULL;
    w->tprev = NULL;
    w->buf = NULL;
    w->bw = 0;
    w->bh = 0;
    w->dirty_valid = 0;
    w->has_content = 0;
    w->damage_shown = 0;
    w->geom_pending = 0;
    w->expose_pending = 0;
    w->dirty_seq = 0;
    w->shown_seq = 0;
    w->acked_seq = 0;
    if (z_grow() != 0)
    {
        free(w);
        return NULL;
    }
    g_z[g_nwin++] = w;
    tlist_append(w);
    return w;
}

void win_unlink_z(struct win *w)
{
    int zi;

    if (w == NULL)
        return;
    for (zi = 0; zi < g_nwin; zi++)
    {
        if (g_z[zi] == w)
        {
            for (; zi + 1 < g_nwin; zi++)
                g_z[zi] = g_z[zi + 1];
            g_nwin--;
            return;
        }
    }
}

void win_sync_client(struct win *w)
{
    uint32_t th = title_h();

    w->win.x = w->frame.x + COMP_BORDER;
    w->win.y = w->frame.y + COMP_BORDER + th;
    w->win.w = w->frame.w > 2 * COMP_BORDER ? w->frame.w - 2 * COMP_BORDER : 0;
    w->win.h = w->frame.h > 2 * COMP_BORDER + th
                   ? w->frame.h - 2 * COMP_BORDER - th
                   : 0;
}

int win_sync_buffer(struct win *w)
{
    uint32_t nw;
    uint32_t nh;
    uint32_t *nb;
    uint32_t cw;
    uint32_t ch;
    uint32_t j;

    if (w == NULL)
        return -1;
    nw = w->win.w;
    nh = w->win.h;
    if (nw == 0 || nh == 0)
        return 0;
    if (w->buf != NULL && nw == w->bw && nh == w->bh)
        return 0;
    nb = (uint32_t *)malloc((unsigned long)nw * (unsigned long)nh * 4u);
    if (nb == NULL)
    {
        log_failure("COMP", "window %lu buffer %ux%u OOM, keep %ux%u\n",
                    w->seq, nw, nh, w->bw, w->bh);
        return -1;
    }
    cw = 0;
    ch = 0;
    if (w->buf != NULL)
    {
        cw = w->bw < nw ? w->bw : nw;
        ch = w->bh < nh ? w->bh : nh;
        for (j = 0; j < ch; j++)
        {
            uint32_t i;

            for (i = 0; i < cw; i++)
                nb[(unsigned long)j * nw + i] =
                    w->buf[(unsigned long)j * w->bw + i];
        }
        free(w->buf);
    }
    w->buf = nb;
    w->bw = nw;
    w->bh = nh;
    w->dirty.x = 0;
    w->dirty.y = 0;
    w->dirty.w = nw;
    w->dirty.h = nh;
    w->dirty_valid = 1;
    w->dirty_seq++;
    return 0;
}

void win_teardown(struct win *w, const char *why)
{
    unsigned id;

    if (w == NULL)
        return;
    id = (unsigned)w->seq;
    if (why != NULL && strcmp(why, "closed") == 0)
        log_success("COMP", "window %u lost (%s, evt drops %lu)\n", id, why,
                    g_evt_drops);
    else
        log_failure("COMP", "window %u lost (%s, evt drops %lu)\n", id,
                    why != NULL ? why : "?", g_evt_drops);
    g_evt_drops = 0;
    /* cmdfd 与 evtfd 是同一条全双工 socket：只关闭一次 */
    if (w->cmdfd >= 0)
        close(w->cmdfd);
    if (w->evtfd >= 0 && w->evtfd != w->cmdfd)
        close(w->evtfd);
    w->cmdfd = -1;
    w->evtfd = -1;
    if (w->buf != NULL)
    {
        free(w->buf);
        w->buf = NULL;
    }
    w->bw = 0;
    w->bh = 0;
    win_unlink_z(w);
    tlist_remove(w);
    if (g_focus == w)
        g_focus = NULL;
    if (g_dragwin == w)
        g_dragwin = NULL;
    if (g_resizewin == w)
    {
        g_resizewin = NULL;
        g_resize_mode = -1;
    }
    if (g_btnwin == w)
    {
        g_btnwin = NULL;
        g_btnid = -1;
    }
    if (g_curw == w)
        g_curw = NULL;
    free(w);
}

/* 屏幕重绘 */
void repaint_all()
{
    int zi;

    /* 擦除光标 */

    /* 绘制桌面背景 */
    paint_desktop_rect(0, 0, g_width, g_height);

    /* 按顺序绘制窗口外边框 */
    for (zi = 0; zi < g_nwin; zi++)
    {
        struct win *w = g_z[zi];

        if (w != NULL)
            frame_paint(w);
    }

    /* 擦除光标 */

    /* 绘制任务栏 */
    paint_taskbar();

    /* 绘制光标 */
}

void repaint_layout()
{
    repaint_all();
    g_layout_gen++;
}

void layout_changed()
{
    repaint_all_composite();
}

static int rect_covers(const comp_rect_t *a, const comp_rect_t *b)
{
    return b->x >= a->x && b->y >= a->y &&
           b->x + b->w <= a->x + a->w && b->y + b->h <= a->y + a->h;
}

static int frame_overlap(const comp_rect_t *a, const comp_rect_t *b);

static void repaint_covered_frames(struct win *w, const comp_rect_t *oldf)
{
    int zi;

    for (zi = 0; zi < g_nwin; zi++)
    {
        struct win *o = g_z[zi];

        if (o != NULL && o != w && !o->minimized &&
            frame_overlap(&o->frame, oldf))
            frame_paint(o);
    }
}

static void dirty_uncovered(struct win *o, const comp_rect_t *r)
{
    uint32_t cx0;
    uint32_t cy0;
    uint32_t cx1;
    uint32_t cy1;

    if (o == NULL || o->minimized)
        return;
    cx0 = r->x > o->win.x ? r->x : o->win.x;
    cy0 = r->y > o->win.y ? r->y : o->win.y;
    cx1 = r->x + r->w < o->win.x + o->win.w ? r->x + r->w
                                            : o->win.x + o->win.w;
    cy1 = r->y + r->h < o->win.y + o->win.h ? r->y + r->h
                                            : o->win.y + o->win.h;
    if (cx1 > cx0 && cy1 > cy0)
        win_dirty_rect(o, cx0 - o->win.x, cy0 - o->win.y,
                       cx1 - cx0, cy1 - cy0);
}

/* 把指定窗口置顶并设为当前焦点窗口 */
int win_focus_raise(struct win *w)
{
    struct win *old;

    if (w == NULL)
        return 0;
    if (w->focused && g_focus == w && !w->minimized &&
        g_nwin > 0 && g_z[g_nwin - 1] == w)
        return 0;
    if (w->minimized)
        log_success("COMP", "window %lu unminimized\n", w->seq);
    w->minimized = 0;
    old = g_focus;
    if (old != NULL && old != w)
    {
        old->focused = 0;
        ipc_send_focus(old, 0);
    }
    win_unlink_z(w);
    g_z[g_nwin++] = w;
    w->focused = 1;
    g_focus = w;
    ipc_send_focus(w, 1);
    if (old != NULL && old != w)
        frame_paint(old);
    frame_paint(w);
    repaint_taskbar();
    win_dirty_rect(w, 0, 0, w->win.w, w->win.h);
    g_layout_gen++;
    return 1;
}

void refocus_top(void)
{
    int zi;

    if (g_focus != NULL || g_nwin <= 0)
        return;
    for (zi = g_nwin - 1; zi >= 0; zi--)
    {
        struct win *top = g_z[zi];

        if (top == NULL || top->minimized)
            continue;
        top->focused = 1;
        g_focus = top;
        ipc_send_focus(top, 1);
        return;
    }
}

static int frame_overlap(const comp_rect_t *a, const comp_rect_t *b)
{
    uint32_t ax1 = a->x + a->w;
    uint32_t ay1 = a->y + a->h;
    uint32_t bx1 = b->x + b->w;
    uint32_t by1 = b->y + b->h;

    return a->x < bx1 && b->x < ax1 && a->y < by1 && b->y < ay1;
}

int move_window(struct win *w, int nx, int ny)
{
    uint32_t dh = g_height > taskbar_h() ? g_height - taskbar_h() : g_height;
    int max_x;
    int max_y;

    if (w == NULL || w->maximized)
        return -1;
    max_x = (int)g_width - (int)w->frame.w;
    max_y = (int)dh - (int)w->frame.h;
    if (nx < 0)
        nx = 0;
    if (ny < 0)
        ny = 0;
    if (max_x < 0 || max_y < 0)
        return -1;
    if (nx > max_x)
        nx = max_x;
    if (ny > max_y)
        ny = max_y;
    if ((uint32_t)nx == w->frame.x && (uint32_t)ny == w->frame.y)
        return 0;
    {
        comp_rect_t oldf = w->frame;
        int zi;

        w->frame.x = (uint32_t)nx;
        w->frame.y = (uint32_t)ny;
        win_sync_client(w);
        paint_move_gap(w, &oldf);
        repaint_covered_frames(w, &oldf);
        frame_paint(w);
        win_dirty_rect(w, 0, 0, w->win.w, w->win.h);
        g_layout_gen++;
        for (zi = 0; zi < g_nwin; zi++)
        {
            struct win *o = g_z[zi];

            if (o != NULL && o != w && !o->minimized &&
                frame_overlap(&o->frame, &oldf))
                dirty_uncovered(o, &oldf);
        }
    }
    return send_win_geom_move(w);
}

#define RESIZE_MIN_W 200
#define RESIZE_MIN_H 120

int resize_window(struct win *w, int mode, uint32_t cx, uint32_t cy)
{
    uint32_t dh = g_height > taskbar_h() ? g_height - taskbar_h() : g_height;
    int x0;
    int y0;
    int x1;
    int y1;
    int left;
    int top;

    if (w == NULL || w->maximized || !FRAME_HIT_IS_RESIZE(mode))
        return -1;
    x0 = (int)w->frame.x;
    y0 = (int)w->frame.y;
    x1 = x0 + (int)w->frame.w;
    y1 = y0 + (int)w->frame.h;
    left = (mode == FRAME_HIT_BORDER_L || mode == FRAME_HIT_CORNER_TL ||
            mode == FRAME_HIT_CORNER_BL);
    top = (mode == FRAME_HIT_CORNER_TL || mode == FRAME_HIT_CORNER_TR);
    if (left)
        x0 = (int)cx;
    else
        x1 = (int)cx + 1;
    if (top)
        y0 = (int)cy;
    else if (mode != FRAME_HIT_BORDER_L && mode != FRAME_HIT_BORDER_R)
        y1 = (int)cy + 1;
    if (x1 - x0 < RESIZE_MIN_W)
    {
        if (left)
            x0 = x1 - RESIZE_MIN_W;
        else
            x1 = x0 + RESIZE_MIN_W;
    }
    if (y1 - y0 < RESIZE_MIN_H)
    {
        if (top)
            y0 = y1 - RESIZE_MIN_H;
        else
            y1 = y0 + RESIZE_MIN_H;
    }
    if (left && x0 < 0)
        x0 = 0;
    if (!left && x1 > (int)g_width)
        x1 = (int)g_width;
    if (top && y0 < 0)
        y0 = 0;
    if (!top && (mode == FRAME_HIT_BORDER_B || mode == FRAME_HIT_CORNER_BL || mode == FRAME_HIT_CORNER_BR) &&
        y1 > (int)dh)
        y1 = (int)dh;
    if (x1 - x0 < RESIZE_MIN_W || y1 - y0 < RESIZE_MIN_H)
        return -1;
    if ((uint32_t)x0 == w->frame.x && (uint32_t)y0 == w->frame.y &&
        (uint32_t)(x1 - x0) == w->frame.w &&
        (uint32_t)(y1 - y0) == w->frame.h)
        return 0;
    {
        comp_rect_t oldf = w->frame;
        int zi;

        w->frame.x = (uint32_t)x0;
        w->frame.y = (uint32_t)y0;
        w->frame.w = (uint32_t)(x1 - x0);
        w->frame.h = (uint32_t)(y1 - y0);
        win_sync_client(w);
        win_sync_buffer(w);
        paint_move_gap(w, &oldf);
        paint_grow_gap(w, &oldf);
        repaint_covered_frames(w, &oldf);
        frame_paint(w);
        g_layout_gen++;
        for (zi = 0; zi < g_nwin; zi++)
        {
            struct win *o = g_z[zi];

            if (o != NULL && o != w && !o->minimized &&
                frame_overlap(&o->frame, &oldf))
                dirty_uncovered(o, &oldf);
        }
    }
    /* 缩放期间不阻塞等客户端：登记 GEOM+EXPOSE，由主循环非阻塞补发 */
    w->geom_pending = 1;
    w->expose_pending = 1;
    return 0;
}

void win_minimize(struct win *w)
{
    if (w == NULL || w->minimized)
        return;
    w->minimized = 1;
    if (g_focus == w)
    {
        w->focused = 0;
        g_focus = NULL;
    }
    if (g_dragwin == w)
        g_dragwin = NULL;
    if (g_resizewin == w)
    {
        g_resizewin = NULL;
        g_resize_mode = -1;
    }
    if (g_btnwin == w)
    {
        g_btnwin = NULL;
        g_btnid = -1;
    }
    log_success("COMP", "window %lu minimized\n", w->seq);
    refocus_top();
    layout_changed();
}

void win_toggle_max(struct win *w)
{
    uint32_t dh;

    if (w == NULL)
        return;
    dh = g_height > taskbar_h() ? g_height - taskbar_h() : g_height;
    if (!w->maximized)
    {
        w->restore = w->frame;
        w->maximized = 1;
        w->frame.x = 0;
        w->frame.y = 0;
        w->frame.w = g_width;
        w->frame.h = dh;
        log_success("COMP", "window %lu maximized\n", w->seq);
    }
    else
    {
        w->maximized = 0;
        w->frame = w->restore;
        if (w->frame.x + w->frame.w > g_width)
            w->frame.x = g_width > w->frame.w ? g_width - w->frame.w : 0;
        if (w->frame.y + w->frame.h > dh)
            w->frame.y = dh > w->frame.h ? dh - w->frame.h : 0;
        log_success("COMP", "window %lu restored\n", w->seq);
    }
    win_sync_client(w);
    win_sync_buffer(w);
    layout_changed();
    send_win_geom(w);
}

struct win *taskbar_nth(int n)
{
    struct win *w;

    if (n < 0)
        return NULL;
    for (w = g_whead; w != NULL; w = w->tnext)
    {
        if (n-- == 0)
            return w;
    }
    return NULL;
}

struct win *win_by_seq(unsigned long seq)
{
    struct win *w;

    for (w = g_whead; w != NULL; w = w->tnext)
    {
        if (w->seq == seq)
            return w;
    }
    return NULL;
}

int taskbar_count()
{
    return g_nwin;
}

/* 根据位置找到最顶层窗口 */
struct win *hit_top(uint32_t x, uint32_t y)
{
    int zi;

    for (zi = g_nwin - 1; zi >= 0; zi--)
    {
        if (frame_hit(g_z[zi], x, y) != FRAME_HIT_NONE)
            return g_z[zi];
    }
    return NULL;
}
