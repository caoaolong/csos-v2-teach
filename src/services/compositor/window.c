#include "comp.h"
#include "frame.h"
#include <stdio.h>
#include <unistd.h>

/* v2 多窗口：窗口数组 + z 序（g_z 底→顶存槽位号），rendezvous 对只做分配。
 * 本文件只拥有“窗口模型与状态”，窗框绘制/命中在 frame.c。 */

struct win g_wins[COMP_MAX_WIN];
int g_z[COMP_MAX_WIN]; /* z 序，底→顶 */
int g_nwin;
int g_focus;         /* 聚焦槽位，-1=无 */
uint32_t g_mbuttons; /* 按键电平：bit0 左 bit1 右 bit2 中 */
int g_dragwin = -1;  /* 正在拖拽的窗口槽位（单指针） */
int g_btnwin = -1;   /* 标题栏按钮已 arm 的窗口槽位 */
int g_btnid = -1;    /* 已 arm 的按钮 id（CAP_*） */
int g_resizewin = -1;  /* 正在缩放的窗口槽位（单指针） */
int g_resize_mode = -1; /* 缩放模式（FRAME_HIT_* 边框/角码） */
int g_spawn_armed;   /* 在任务栏启动钮上按下，松开即拉起 */
int g_spawn_pending; /* 已 fork 等对端 CREATE；防连点起两个 */
int g_spawn_ttl;     /* pending 超时计数 */
int g_drag_ox;       /* 抓取点相对窗左上角偏移 */
int g_drag_oy;
unsigned long g_evt_drops;
unsigned long g_layout_gen; /* 每次重排 +1：输入层据此跳过过期的悬停定点重绘 */
struct win *g_curw; /* 当前服务窗口（exec_* 用它定位客户区） */
static unsigned long g_win_seq; /* 建窗序号分配器：只增不减，任务栏据此稳定排序 */

/* 按槽位取窗口（须 used） */
struct win *win_at(int idx)
{
    if (idx < 0 || idx >= COMP_MAX_WIN || !g_wins[idx].used)
        return NULL;
    return &g_wins[idx];
}

/* 分配空槽（返回槽号，满返回 -1）；新窗置顶 */
int win_alloc(void)
{
    int i;

    for (i = 0; i < COMP_MAX_WIN; i++)
    {
        if (!g_wins[i].used)
        {
            g_wins[i].used = 1;
            g_wins[i].focused = 0;
            g_wins[i].seq = ++g_win_seq;
            g_wins[i].minimized = 0;
            g_wins[i].maximized = 0;
            g_wins[i].cmdfd = -1;
            g_wins[i].evtfd = -1;
            g_wins[i].established = 0;
            g_wins[i].eof_grace = 0;
            g_wins[i].cursor_sent = 0;
            g_z[g_nwin++] = i;
            return i;
        }
    }
    return -1;
}

/* z 序中摘掉槽位 */
void win_unlink_z(int idx)
{
    int zi;

    for (zi = 0; zi < g_nwin; zi++)
    {
        if (g_z[zi] == idx)
        {
            for (; zi + 1 < g_nwin; zi++)
                g_z[zi] = g_z[zi + 1];
            g_nwin--;
            return;
        }
    }
}

/* 由 frame 推出客户区几何（移动/缩放/最大化后统一调用） */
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

/* 销毁窗口：排空→关两端→摘槽→焦点/拖拽/按钮状态清理 */
void win_teardown(int idx, const char *why, int drain_evt)
{
    struct win *w = win_at(idx);

    if (w == NULL)
        return;
    printf("compositor: window %d lost (%s, evt drops %lu)\n", idx, why,
           g_evt_drops);
    g_evt_drops = 0;
    drain_fd(w->cmdfd);
    if (w->cmdfd >= 0)
        close(w->cmdfd);
    if (drain_evt) /* CLOSE 已在管道里时跳过，见 do_close */
        drain_evt_pipe_slot(idx);
    if (w->evtfd >= 0)
        close(w->evtfd);
    w->used = 0;
    w->cmdfd = -1;
    w->evtfd = -1;
    win_unlink_z(idx);
    if (g_focus == idx)
        g_focus = -1;
    if (g_dragwin == idx)
        g_dragwin = -1;
    if (g_resizewin == idx)
    {
        g_resizewin = -1;
        g_resize_mode = -1;
    }
    if (g_btnwin == idx)
    {
        g_btnwin = -1;
        g_btnid = -1;
    }
}

void repaint_all(void)
{
    int zi;

    cursor_paint(g_cx, g_cy, 1); /* 藏：以下绘制不经保存区 */
    paint_desktop_rect(0, 0, g_width, g_height);
    for (zi = 0; zi < g_nwin; zi++)
    {
        struct win *w = win_at(g_z[zi]);

        if (w != NULL)
            frame_paint(w); /* 内部 hide/show 幂等，结束时光标是显的 */
    }
    cursor_paint(g_cx, g_cy, 1); /* 任务栏前再藏：frame 末尾已重显 */
    paint_taskbar();
    cursor_paint(g_cx, g_cy, 0); /* 收尾重存，全帧干净 */
}

/* 重画整屏并推进布局代数；不通知客户端（调用方决定 EXPOSE 谁）。
 * 悬停定点重绘用它判断本轮是否已整屏重画过。 */
void repaint_layout(void)
{
    repaint_all();
    g_layout_gen++;
}

/* 布局变化后：重排 + 给可见窗发整窗 EXPOSE（客户端重画内容） */
void layout_changed(void)
{
    comp_rect_t dmg;
    int zi;

    dmg.x = 0;
    dmg.y = 0;
    dmg.w = 0;
    dmg.h = 0;
    repaint_layout();
    for (zi = 0; zi < g_nwin; zi++)
    {
        struct win *w = win_at(g_z[zi]);

        if (w != NULL && !w->minimized)
            evt_send_on(w, COMP_MSG_EXPOSE, &dmg, sizeof(dmg));
    }
}

/* a 是否完整包住 b（用于判断下层窗是否被完全遮挡） */
static int rect_covers(const comp_rect_t *a, const comp_rect_t *b)
{
    return b->x >= a->x && b->y >= a->y &&
           b->x + b->w <= a->x + a->w && b->y + b->h <= a->y + a->h;
}

/* 聚焦并置顶；最小化的窗被聚焦即还原。
 * 返回 1=状态有变化（已重排并通知需要重画的窗），0=本来就在顶层聚焦。
 * 点击已聚焦窗走 0 分支：不再整屏重绘、不再让客户端全量重画（否则每次
 * 点击都闪一下）。标题栏按下态由调用方定点重画。 */
int win_focus_raise(int idx)
{
    struct win *w = win_at(idx);
    struct win *old;
    comp_rect_t dmg;
    uint32_t one = 1;
    uint32_t zero = 0;
    int zi;

    if (w == NULL)
        return 0;
    if (w->focused && g_focus == idx && !w->minimized &&
        g_nwin > 0 && g_z[g_nwin - 1] == idx)
        return 0; /* 已在顶层聚焦：什么都不用做 */
    if (w->minimized)
        printf("compositor: window %d unminimized\n", idx);
    w->minimized = 0;
    old = win_at(g_focus);
    if (old != NULL && old != w)
    {
        old->focused = 0;
        evt_send_on(old, COMP_MSG_FOCUS, &zero, sizeof(zero));
    }
    win_unlink_z(idx);
    g_z[g_nwin++] = idx;
    w->focused = 1;
    g_focus = idx;
    evt_send_on(w, COMP_MSG_FOCUS, &one, sizeof(one));
    repaint_layout();
    /* 被新顶窗完整遮住的下层窗不用重画（看不见），只通知真正可见的窗 */
    dmg.x = 0;
    dmg.y = 0;
    dmg.w = 0;
    dmg.h = 0;
    for (zi = 0; zi < g_nwin; zi++)
    {
        struct win *o = win_at(g_z[zi]);

        if (o == NULL || o->minimized)
            continue;
        if (o != w && rect_covers(&w->frame, &o->frame))
            continue;
        evt_send_on(o, COMP_MSG_EXPOSE, &dmg, sizeof(dmg));
    }
    return 1;
}

/* 焦点空了且还有可见窗：把焦点给最上面的可见窗（teardown/最小化后调用） */
void refocus_top(void)
{
    int zi;

    if (g_focus >= 0 || g_nwin <= 0)
        return;
    for (zi = g_nwin - 1; zi >= 0; zi--)
    {
        struct win *top = win_at(g_z[zi]);
        uint32_t one = 1;

        if (top == NULL || top->minimized)
            continue;
        top->focused = 1;
        g_focus = g_z[zi];
        evt_send_on(top, COMP_MSG_FOCUS, &one, sizeof(one));
        return;
    }
}

/* 移动窗口：重排重画，下发新几何；最大化状态下固定铺满，忽略拖动 */
int move_window(struct win *w, int nx, int ny)
{
    /* 窗框不得压住任务栏：活动区为屏高减任务栏高 */
    uint32_t dh = g_height > taskbar_h() ? g_height - taskbar_h() : g_height;
    int max_x;
    int max_y;

    if (w == NULL || !w->used || w->maximized)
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
    w->frame.x = (uint32_t)nx;
    w->frame.y = (uint32_t)ny;
    win_sync_client(w);
    printf("compositor: window moved to %d,%d\n", nx, ny);
    /* 拖动重排：只给“被移动窗之外”的可见窗发 EXPOSE（移动会露出它们），
     * 被移动窗由 WIN_GEOM 自行重画，避免同一次移动两次全量重画。 */
    {
        comp_rect_t dmg;
        int zi;

        dmg.x = 0;
        dmg.y = 0;
        dmg.w = 0;
        dmg.h = 0;
        repaint_layout();
        for (zi = 0; zi < g_nwin; zi++)
        {
            struct win *o = win_at(g_z[zi]);

            if (o != NULL && o != w && !o->minimized)
                evt_send_on(o, COMP_MSG_EXPOSE, &dmg, sizeof(dmg));
        }
    }
    return send_win_geom(w);
}

/* 缩放窗口：mode 为 FRAME_HIT_* 边框/角码，(cx,cy) 为当前指针。
 * 固定对边，只动抓取边；钳制到桌面且不小于最小尺寸。成功返回 0。 */
#define RESIZE_MIN_W 200
#define RESIZE_MIN_H 120

int resize_window(struct win *w, int mode, uint32_t cx, uint32_t cy)
{
    /* 窗框不得压住任务栏：活动区为屏高减任务栏高 */
    uint32_t dh = g_height > taskbar_h() ? g_height - taskbar_h() : g_height;
    int x0;
    int y0;
    int x1;
    int y1;
    int left;
    int top;

    if (w == NULL || !w->used || w->maximized || !FRAME_HIT_IS_RESIZE(mode))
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
        x1 = (int)cx + 1; /* 指针所在像素计入 */
    if (top)
        y0 = (int)cy;
    else if (mode != FRAME_HIT_BORDER_L && mode != FRAME_HIT_BORDER_R)
        y1 = (int)cy + 1;
    /* 最小尺寸：只回调动边 */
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
    /* 钳制到桌面：只回调动边（对边固定且此前合法） */
    if (left && x0 < 0)
        x0 = 0;
    if (!left && x1 > (int)g_width)
        x1 = (int)g_width;
    if (top && y0 < 0)
        y0 = 0;
    if (!top && (mode == FRAME_HIT_BORDER_B ||
                 mode == FRAME_HIT_CORNER_BL ||
                 mode == FRAME_HIT_CORNER_BR) &&
        y1 > (int)dh)
        y1 = (int)dh;
    if (x1 - x0 < RESIZE_MIN_W || y1 - y0 < RESIZE_MIN_H)
        return -1;
    if ((uint32_t)x0 == w->frame.x && (uint32_t)y0 == w->frame.y &&
        (uint32_t)(x1 - x0) == w->frame.w &&
        (uint32_t)(y1 - y0) == w->frame.h)
        return 0;
    w->frame.x = (uint32_t)x0;
    w->frame.y = (uint32_t)y0;
    w->frame.w = (uint32_t)(x1 - x0);
    w->frame.h = (uint32_t)(y1 - y0);
    win_sync_client(w);
    printf("compositor: window resized to %dx%d @%d,%d\n",
           x1 - x0, y1 - y0, x0, y0);
    /* 与移动同策略：重排，只给其它可见窗发 EXPOSE，被缩窗走 WIN_GEOM */
    {
        comp_rect_t dmg;
        int zi;

        dmg.x = 0;
        dmg.y = 0;
        dmg.w = 0;
        dmg.h = 0;
        repaint_layout();
        for (zi = 0; zi < g_nwin; zi++)
        {
            struct win *o = win_at(g_z[zi]);

            if (o != NULL && o != w && !o->minimized)
                evt_send_on(o, COMP_MSG_EXPOSE, &dmg, sizeof(dmg));
        }
    }
    return send_win_geom(w);
}

/* 最小化：从绘制/命中中隐去，焦点转给下一个可见窗；任务栏标签常驻 */
void win_minimize(struct win *w)
{
    int idx;

    if (w == NULL || !w->used || w->minimized)
        return;
    idx = (int)(w - g_wins);
    w->minimized = 1;
    if (g_focus == idx)
    {
        w->focused = 0;
        g_focus = -1;
    }
    if (g_dragwin == idx)
        g_dragwin = -1;
    if (g_btnwin == idx)
    {
        g_btnwin = -1;
        g_btnid = -1;
    }
    printf("compositor: window %d minimized\n", idx);
    refocus_top();
    layout_changed();
}

/* 最大化/还原：记下还原几何，铺满桌面（任务栏以上） */
void win_toggle_max(struct win *w)
{
    uint32_t dh;

    if (w == NULL || !w->used)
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
        printf("compositor: window %d maximized\n", (int)(w - g_wins));
    }
    else
    {
        w->maximized = 0;
        w->frame = w->restore;
        if (w->frame.x + w->frame.w > g_width)
            w->frame.x = g_width > w->frame.w ? g_width - w->frame.w : 0;
        if (w->frame.y + w->frame.h > dh)
            w->frame.y = dh > w->frame.h ? dh - w->frame.h : 0;
        printf("compositor: window %d restored\n", (int)(w - g_wins));
    }
    win_sync_client(w);
    layout_changed();
    send_win_geom(w);
}

/* 第 n 个任务栏标签对应的窗口槽位：按建窗序号排序，聚焦/置顶不改变它。
 * 调用方保证 n>=0；返回 -1 表示没有第 n 个标签。 */
int taskbar_nth(int n)
{
    int order[COMP_MAX_WIN];
    int m = 0;
    int i;
    int j;

    if (n < 0)
        return -1;
    for (i = 0; i < COMP_MAX_WIN; i++)
    {
        if (g_wins[i].used)
            order[m++] = i;
    }
    for (i = 0; i < m; i++)
    {
        for (j = i + 1; j < m; j++)
        {
            if (g_wins[order[j]].seq < g_wins[order[i]].seq)
            {
                int t = order[i];

                order[i] = order[j];
                order[j] = t;
            }
        }
    }
    return n < m ? order[n] : -1;
}

/* 顶层命中：z 序从顶到底，返回槽位号，-1=点空（最小化窗不参与） */
int hit_top(uint32_t x, uint32_t y)
{
    int zi;

    for (zi = g_nwin - 1; zi >= 0; zi--)
    {
        if (frame_hit(&g_wins[g_z[zi]], x, y) != FRAME_HIT_NONE)
            return g_z[zi];
    }
    return -1;
}
