#include "comp.h"
#include "frame.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

cs_window_t *cs_desktop_first(cs_desktop_t *desktop)
{
    return desktop != NULL ? desktop->window_head : NULL;
}

cs_window_t *cs_desktop_next(cs_desktop_t *desktop, cs_window_t *window)
{
    (void)desktop;
    return window != NULL ? window->tnext : NULL;
}

static int desktop_z_grow(cs_desktop_t *desktop)
{
    int ncap = desktop->z_capacity != 0 ? desktop->z_capacity * 2 : 8;
    cs_window_t **nz;

    if (desktop->window_count < desktop->z_capacity)
        return 0;
    nz = (cs_window_t **)realloc(desktop->z_order,
                                 (unsigned long)ncap * sizeof(*nz));
    if (nz == NULL)
        return -1;
    desktop->z_order = nz;
    desktop->z_capacity = ncap;
    return 0;
}

static void desktop_tlist_append(cs_desktop_t *desktop, cs_window_t *w)
{
    w->tnext = NULL;
    w->tprev = desktop->window_tail;
    if (desktop->window_tail != NULL)
        desktop->window_tail->tnext = w;
    else
        desktop->window_head = w;
    desktop->window_tail = w;
}

static void desktop_tlist_remove(cs_desktop_t *desktop, cs_window_t *w)
{
    if (w->tprev != NULL)
        w->tprev->tnext = w->tnext;
    else
        desktop->window_head = w->tnext;
    if (w->tnext != NULL)
        w->tnext->tprev = w->tprev;
    else
        desktop->window_tail = w->tprev;
    w->tnext = NULL;
    w->tprev = NULL;
}

static int window_focus_raise(cs_window_t *w);

static void window_bind_methods(cs_window_t *w)
{
    w->sync_client_geometry = win_sync_client;
    w->sync_buffer = win_sync_buffer;
    w->destroy = win_teardown;
    w->focus_raise = window_focus_raise;
    w->move_to = move_window;
    w->resize_to = resize_window;
    w->minimize = win_minimize;
    w->toggle_maximize = win_toggle_max;
    w->add_dirty_rect = win_dirty_rect;
    w->request_close = do_close;

    w->send_event = evt_send_on;
    w->forward_input = forward_events;
    w->send_cursor = send_cursor;
    w->send_geometry = send_win_geom;
    w->send_geometry_moved = send_win_geom_move;
    w->send_focus = ipc_send_focus;

    w->paint = frame_paint;
    w->paint_caption = frame_paint_caption;
    w->hit_test = frame_hit;
    w->caption_at = frame_caption_at;
}

cs_window_t *cs_desktop_new_window(cs_desktop_t *desktop)
{
    cs_window_t *w;

    if (desktop == NULL)
        return NULL;
    w = (cs_window_t *)malloc(sizeof(*w));
    if (w == NULL)
        return NULL;
    window_bind_methods(w);
    w->desktop = desktop;
    w->focused = 0;
    w->seq = ++desktop->window_sequence;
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
    w->frame_open = 0;
    w->has_content = 0;
    w->damage_shown = 0;
    w->geom_pending = 0;
    w->expose_pending = 0;
    w->dirty_seq = 0;
    w->shown_seq = 0;
    w->acked_seq = 0;
    if (desktop_z_grow(desktop) != 0)
    {
        free(w);
        return NULL;
    }
    desktop->z_order[desktop->window_count++] = w;
    desktop_tlist_append(desktop, w);
    return w;
}

void cs_desktop_unlink_z(cs_desktop_t *desktop, cs_window_t *w)
{
    int zi;

    if (desktop == NULL || w == NULL)
        return;
    for (zi = 0; zi < desktop->window_count; zi++)
    {
        if (desktop->z_order[zi] == w)
        {
            for (; zi + 1 < desktop->window_count; zi++)
                desktop->z_order[zi] = desktop->z_order[zi + 1];
            desktop->window_count--;
            return;
        }
    }
}

void win_sync_client(cs_window_t *w)
{
    uint32_t th = g_compositor.renderer.title_h(&g_compositor.renderer);

    w->win.x = w->frame.x + COMP_BORDER;
    w->win.y = w->frame.y + COMP_BORDER + th;
    w->win.w = w->frame.w > 2 * COMP_BORDER ? w->frame.w - 2 * COMP_BORDER : 0;
    w->win.h = w->frame.h > 2 * COMP_BORDER + th
                   ? w->frame.h - 2 * COMP_BORDER - th
                   : 0;
}

int win_sync_buffer(cs_window_t *w)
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
    for (j = 0; j < (unsigned long)nw * (unsigned long)nh; j++)
        nb[j] = COMP_BG_RGB;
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

void win_teardown(cs_window_t *w, const char *why)
{
    cs_desktop_t *d;
    unsigned id;

    if (w == NULL)
        return;
    d = w->desktop != NULL ? w->desktop : &g_compositor.desktop;
    id = (unsigned)w->seq;
    if (why != NULL && strcmp(why, "closed") == 0)
        log_success("COMP", "window %u lost (%s, evt drops %lu)\n", id, why,
                    d->event_drops);
    else
        log_failure("COMP", "window %u lost (%s, evt drops %lu)\n", id,
                    why != NULL ? why : "?", d->event_drops);
    d->event_drops = 0;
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
    cs_desktop_unlink_z(d, w);
    desktop_tlist_remove(d, w);
    if (d->focused_window == w)
        d->focused_window = NULL;
    if (d->drag_window == w)
        d->drag_window = NULL;
    if (d->resize_window == w)
    {
        d->resize_window = NULL;
        d->resize_mode = -1;
    }
    if (d->button_window == w)
    {
        d->button_window = NULL;
        d->button_id = -1;
    }
    if (d->current_window == w)
        d->current_window = NULL;
    w->desktop = NULL;
    free(w);
}

/* 屏幕重绘 */
void repaint_all()
{
    int zi;

    /* 擦除光标 */

    /* 绘制桌面背景 */
    g_compositor.renderer.paint_desktop_rect(&g_compositor.renderer, 0, 0, g_compositor.renderer.width, g_compositor.renderer.height);

    /* 按顺序绘制窗口外边框 */
    for (zi = 0; zi < g_compositor.desktop.window_count; zi++)
    {
        cs_window_t *w = g_compositor.desktop.z_order[zi];

        if (w != NULL)
            frame_paint(w);
    }

    /* 擦除光标 */

    /* 绘制任务栏 */
    g_compositor.taskbar.paint(&g_compositor.taskbar);

    /* 绘制光标 */
}

void layout_changed()
{
    g_compositor.renderer.repaint_all_composite(&g_compositor.renderer);
}

static int rect_covers(const comp_rect_t *a, const comp_rect_t *b)
{
    return b->x >= a->x && b->y >= a->y &&
           b->x + b->w <= a->x + a->w && b->y + b->h <= a->y + a->h;
}

static int frame_overlap(const comp_rect_t *a, const comp_rect_t *b);

static void repaint_covered_frames(cs_window_t *w, const comp_rect_t *oldf)
{
    int zi;

    for (zi = 0; zi < g_compositor.desktop.window_count; zi++)
    {
        cs_window_t *o = g_compositor.desktop.z_order[zi];

        if (o != NULL && o != w && !o->minimized &&
            frame_overlap(&o->frame, oldf))
            frame_paint(o);
    }
}

static void dirty_uncovered(cs_window_t *o, const comp_rect_t *r)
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
int cs_desktop_focus_raise(cs_desktop_t *d, cs_window_t *w)
{
    cs_window_t *old;

    if (d == NULL || w == NULL)
        return 0;
    if (w->focused && d->focused_window == w && !w->minimized &&
        d->window_count > 0 && d->z_order[d->window_count - 1] == w)
        return 0;
    if (w->minimized)
        log_success("COMP", "window %lu unminimized\n", w->seq);
    w->minimized = 0;
    old = d->focused_window;
    if (old != NULL && old != w)
    {
        old->focused = 0;
        ipc_send_focus(old, 0);
    }
    cs_desktop_unlink_z(d, w);
    d->z_order[d->window_count++] = w;
    w->focused = 1;
    d->focused_window = w;
    ipc_send_focus(w, 1);
    if (old != NULL && old != w)
        frame_paint(old);
    frame_paint(w);
    g_compositor.taskbar.repaint(&g_compositor.taskbar);
    win_dirty_rect(w, 0, 0, w->win.w, w->win.h);
    d->layout_generation++;
    return 1;
}

static int window_focus_raise(cs_window_t *w)
{
    cs_desktop_t *d = w != NULL && w->desktop != NULL ? w->desktop
                                                      : &g_compositor.desktop;
    return cs_desktop_focus_raise(d, w);
}

void cs_desktop_refocus_top(cs_desktop_t *d)
{
    int zi;

    if (d == NULL || d->focused_window != NULL || d->window_count <= 0)
        return;
    for (zi = d->window_count - 1; zi >= 0; zi--)
    {
        cs_window_t *top = d->z_order[zi];

        if (top == NULL || top->minimized)
            continue;
        top->focused = 1;
        d->focused_window = top;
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

int move_window(cs_window_t *w, int nx, int ny)
{
    uint32_t dh = g_compositor.renderer.height > g_compositor.taskbar.height(&g_compositor.taskbar) ? g_compositor.renderer.height - g_compositor.taskbar.height(&g_compositor.taskbar) : g_compositor.renderer.height;
    int max_x;
    int max_y;

    if (w == NULL || w->maximized)
        return -1;
    max_x = (int)g_compositor.renderer.width - (int)w->frame.w;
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
        g_compositor.renderer.paint_move_gap(&g_compositor.renderer, w, &oldf);
        repaint_covered_frames(w, &oldf);
        frame_paint(w);
        win_dirty_rect(w, 0, 0, w->win.w, w->win.h);
        g_compositor.desktop.layout_generation++;
        for (zi = 0; zi < g_compositor.desktop.window_count; zi++)
        {
            cs_window_t *o = g_compositor.desktop.z_order[zi];

            if (o != NULL && o != w && !o->minimized &&
                frame_overlap(&o->frame, &oldf))
                dirty_uncovered(o, &oldf);
        }
    }
    return send_win_geom_move(w);
}

#define RESIZE_MIN_W 200
#define RESIZE_MIN_H 120

int resize_window(cs_window_t *w, int mode, uint32_t cx, uint32_t cy)
{
    uint32_t dh = g_compositor.renderer.height > g_compositor.taskbar.height(&g_compositor.taskbar) ? g_compositor.renderer.height - g_compositor.taskbar.height(&g_compositor.taskbar) : g_compositor.renderer.height;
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
    if (!left && x1 > (int)g_compositor.renderer.width)
        x1 = (int)g_compositor.renderer.width;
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
        g_compositor.renderer.paint_move_gap(&g_compositor.renderer, w, &oldf);
        g_compositor.renderer.paint_grow_gap(&g_compositor.renderer, w, &oldf);
        repaint_covered_frames(w, &oldf);
        frame_paint(w);
        g_compositor.desktop.layout_generation++;
        for (zi = 0; zi < g_compositor.desktop.window_count; zi++)
        {
            cs_window_t *o = g_compositor.desktop.z_order[zi];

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

void win_minimize(cs_window_t *w)
{
    if (w == NULL || w->minimized)
        return;
    w->minimized = 1;
    if (g_compositor.desktop.focused_window == w)
    {
        w->focused = 0;
        g_compositor.desktop.focused_window = NULL;
    }
    if (g_compositor.desktop.drag_window == w)
        g_compositor.desktop.drag_window = NULL;
    if (g_compositor.desktop.resize_window == w)
    {
        g_compositor.desktop.resize_window = NULL;
        g_compositor.desktop.resize_mode = -1;
    }
    if (g_compositor.desktop.button_window == w)
    {
        g_compositor.desktop.button_window = NULL;
        g_compositor.desktop.button_id = -1;
    }
    log_success("COMP", "window %lu minimized\n", w->seq);
    g_compositor.desktop.refocus_top(&g_compositor.desktop);
    layout_changed();
}

void win_toggle_max(cs_window_t *w)
{
    uint32_t dh;

    if (w == NULL)
        return;
    dh = g_compositor.renderer.height > g_compositor.taskbar.height(&g_compositor.taskbar) ? g_compositor.renderer.height - g_compositor.taskbar.height(&g_compositor.taskbar) : g_compositor.renderer.height;
    if (!w->maximized)
    {
        w->restore = w->frame;
        w->maximized = 1;
        w->frame.x = 0;
        w->frame.y = 0;
        w->frame.w = g_compositor.renderer.width;
        w->frame.h = dh;
        log_success("COMP", "window %lu maximized\n", w->seq);
    }
    else
    {
        w->maximized = 0;
        w->frame = w->restore;
        if (w->frame.x + w->frame.w > g_compositor.renderer.width)
            w->frame.x = g_compositor.renderer.width > w->frame.w ? g_compositor.renderer.width - w->frame.w : 0;
        if (w->frame.y + w->frame.h > dh)
            w->frame.y = dh > w->frame.h ? dh - w->frame.h : 0;
        log_success("COMP", "window %lu restored\n", w->seq);
    }
    win_sync_client(w);
    win_sync_buffer(w);
    layout_changed();
    send_win_geom(w);
}

int win_snap_window(cs_window_t *w, int mode, const comp_rect_t *restore)
{
    uint32_t dh;

    if (w == NULL || restore == NULL)
        return 0;
    dh = g_compositor.renderer.height > g_compositor.taskbar.height(&g_compositor.taskbar) ? g_compositor.renderer.height - g_compositor.taskbar.height(&g_compositor.taskbar) : g_compositor.renderer.height;
    if (mode == WIN_SNAP_LEFT)
    {
        w->restore = *restore;
        w->maximized = 0;
        w->frame.x = 0;
        w->frame.y = 0;
        w->frame.w = g_compositor.renderer.width / 2u;
        w->frame.h = dh;
        log_success("COMP", "window %lu snapped left\n", w->seq);
    }
    else if (mode == WIN_SNAP_RIGHT)
    {
        w->restore = *restore;
        w->maximized = 0;
        w->frame.x = g_compositor.renderer.width / 2u;
        w->frame.y = 0;
        w->frame.w = g_compositor.renderer.width - g_compositor.renderer.width / 2u;
        w->frame.h = dh;
        log_success("COMP", "window %lu snapped right\n", w->seq);
    }
    else if (mode == WIN_SNAP_MAX)
    {
        w->restore = *restore;
        w->maximized = 1;
        w->frame.x = 0;
        w->frame.y = 0;
        w->frame.w = g_compositor.renderer.width;
        w->frame.h = dh;
        log_success("COMP", "window %lu snapped max\n", w->seq);
    }
    else
    {
        return 0;
    }
    win_sync_client(w);
    win_sync_buffer(w);
    layout_changed();
    send_win_geom(w);
    return 1;
}

cs_window_t *cs_desktop_taskbar_nth(cs_desktop_t *d, int n)
{
    cs_window_t *w;

    if (d == NULL || n < 0)
        return NULL;
    for (w = d->window_head; w != NULL; w = w->tnext)
    {
        if (n-- == 0)
            return w;
    }
    return NULL;
}

cs_window_t *cs_desktop_by_seq(cs_desktop_t *d, unsigned long seq)
{
    cs_window_t *w;

    if (d == NULL)
        return NULL;
    for (w = d->window_head; w != NULL; w = w->tnext)
    {
        if (w->seq == seq)
            return w;
    }
    return NULL;
}

int cs_desktop_taskbar_count(cs_desktop_t *d)
{
    return d != NULL ? d->window_count : 0;
}

/* 根据位置找到最顶层窗口 */
cs_window_t *cs_desktop_hit_test(cs_desktop_t *d, uint32_t x, uint32_t y)
{
    int zi;

    if (d == NULL)
        return NULL;
    for (zi = d->window_count - 1; zi >= 0; zi--)
    {
        cs_window_t *w = d->z_order[zi];

        if (frame_hit(w, x, y) != FRAME_HIT_NONE)
            return w;
    }
    return NULL;
}

