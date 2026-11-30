#include "comp.h"
#include "frame.h"
#include <stdio.h>
#include <stdlib.h>
#include <unistd.h>

/* 多窗口：堆分配窗口对象 + z 序指针数组（底→顶）+ 创建顺序链表（任务栏）。
 * rendezvous 对只做分配。本文件只拥有“窗口模型与状态”，
 * 窗框绘制/命中在 frame.c。 */

static struct win *g_whead = NULL; /* 创建顺序链表头（任务栏稳定排序用） */
static struct win *g_wtail = NULL;
struct win **g_z = NULL; /* z 序指针数组，底→顶（动态扩容） */
static int g_zcap;
int g_nwin;
struct win *g_focus = NULL; /* 聚焦窗口，NULL=无 */
uint32_t g_mbuttons; /* 按键电平：bit0 左 bit1 右 bit2 中 */
struct win *g_dragwin = NULL; /* 正在拖拽的窗口（单指针） */
struct win *g_btnwin = NULL;  /* 标题栏按钮已 arm 的窗口 */
int g_btnid = -1;             /* 已 arm 的按钮 id（CAP_*） */
struct win *g_resizewin = NULL; /* 正在缩放的窗口（单指针） */
int g_resize_mode = -1;         /* 缩放模式（FRAME_HIT_* 边框/角码） */
int g_spawn_armed;   /* 在任务栏启动钮上按下，松开即拉起 */
int g_spawn_pending; /* 已 fork 等对端 CREATE；防连点起两个 */
int g_spawn_ttl;     /* pending 超时计数 */
int g_drag_ox;       /* 抓取点相对窗左上角偏移 */
int g_drag_oy;
unsigned long g_evt_drops;
unsigned long g_layout_gen; /* 每次重排 +1：输入层据此跳过过期的悬停定点重绘 */
struct win *g_curw; /* 当前服务窗口（exec_* 用它定位客户区） */
static unsigned long g_win_seq; /* 建窗序号分配器：只增不减 */

/* 按创建顺序遍历窗口（供 ipc 轮询私有对用） */
struct win *win_first(void)
{
    return g_whead;
}

struct win *win_next(struct win *w)
{
    return w != NULL ? w->tnext : NULL;
}

/* z 序数组扩容（倍增）；失败返回 -1 */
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

/* 创建顺序链表：尾部追加 */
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

/* 创建顺序链表：摘除 */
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

/* 分配窗口（堆上）：挂入 z 序尾（置顶）与创建链表尾；失败返回 NULL */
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
    w->tnext = NULL;
    w->tprev = NULL;
    if (z_grow() != 0)
    {
        free(w);
        return NULL;
    }
    g_z[g_nwin++] = w;
    tlist_append(w);
    return w;
}

/* z 序中摘掉窗口 */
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

/* 销毁窗口：排空→关两端→摘链→焦点/拖拽/按钮状态清理→释放 */
void win_teardown(struct win *w, const char *why, int drain_evt)
{
    unsigned id;

    if (w == NULL)
        return;
    id = (unsigned)w->seq;
    printf("compositor: window %u lost (%s, evt drops %lu)\n", id, why,
           g_evt_drops);
    g_evt_drops = 0;
    drain_fd(w->cmdfd);
    if (w->cmdfd >= 0)
        close(w->cmdfd);
    if (drain_evt) /* CLOSE 已在管道里时跳过，见 do_close */
        drain_evt_pipe_slot(id);
    if (w->evtfd >= 0)
        close(w->evtfd);
    w->cmdfd = -1;
    w->evtfd = -1;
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

void repaint_all(void)
{
    int zi;

    cursor_paint(g_cx, g_cy, 1); /* 藏：以下绘制不经保存区 */
    paint_desktop_rect(0, 0, g_width, g_height);
    for (zi = 0; zi < g_nwin; zi++)
    {
        struct win *w = g_z[zi];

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
        struct win *w = g_z[zi];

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
int win_focus_raise(struct win *w)
{
    struct win *old;
    comp_rect_t dmg;
    uint32_t one = 1;
    uint32_t zero = 0;
    int zi;

    if (w == NULL)
        return 0;
    if (w->focused && g_focus == w && !w->minimized &&
        g_nwin > 0 && g_z[g_nwin - 1] == w)
        return 0; /* 已在顶层聚焦：什么都不用做 */
    if (w->minimized)
        printf("compositor: window %lu unminimized\n", w->seq);
    w->minimized = 0;
    old = g_focus;
    if (old != NULL && old != w)
    {
        old->focused = 0;
        evt_send_on(old, COMP_MSG_FOCUS, &zero, sizeof(zero));
    }
    win_unlink_z(w);
    g_z[g_nwin++] = w;
    w->focused = 1;
    g_focus = w;
    evt_send_on(w, COMP_MSG_FOCUS, &one, sizeof(one));
    repaint_layout();
    /* 被新顶窗完整遮住的下层窗不用重画（看不见），只通知真正可见的窗 */
    dmg.x = 0;
    dmg.y = 0;
    dmg.w = 0;
    dmg.h = 0;
    for (zi = 0; zi < g_nwin; zi++)
    {
        struct win *o = g_z[zi];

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

    if (g_focus != NULL || g_nwin <= 0)
        return;
    for (zi = g_nwin - 1; zi >= 0; zi--)
    {
        struct win *top = g_z[zi];
        uint32_t one = 1;

        if (top == NULL || top->minimized)
            continue;
        top->focused = 1;
        g_focus = top;
        evt_send_on(top, COMP_MSG_FOCUS, &one, sizeof(one));
        return;
    }
}

/* 两窗框是否有任一像素重叠 */
static int frame_overlap(const comp_rect_t *a, const comp_rect_t *b)
{
    uint32_t ax1 = a->x + a->w;
    uint32_t ay1 = a->y + a->h;
    uint32_t bx1 = b->x + b->w;
    uint32_t by1 = b->y + b->h;

    return a->x < bx1 && b->x < ax1 && a->y < by1 && b->y < ay1;
}

/* 移动窗口：重排重画，下发新几何；最大化状态下固定铺满，忽略拖动 */
int move_window(struct win *w, int nx, int ny)
{
    /* 窗框不得压住任务栏：活动区为屏高减任务栏高 */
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
        /* 拖拽前已置顶，客户区像素整体有效：先搬运，再只补被腾出的
         * 桌面条带（跳过其它可见窗），最后画新窗框。全程不擦客户区，
         * 网格不变的纯移动无需任何客户端重画——从根上消掉
         * “整屏擦掉→等客户端重画”这一帧的闪烁。blit 在此是保留机制，
         * 不再是旧流程里“搬完即被整屏擦掉”的无用功。 */
        uint32_t th = title_h();
        uint32_t ox = w->frame.x;
        uint32_t oy = w->frame.y;
        comp_rect_t oldf = w->frame;
        comp_rect_t dmg;
        int zi;

        cursor_paint(g_cx, g_cy, 1); /* 搬运前后藏光标，防残影 */
        blit_rect(ox + COMP_BORDER, oy + COMP_BORDER + th, w->win.w,
                  w->win.h, (uint32_t)nx + COMP_BORDER,
                  (uint32_t)ny + COMP_BORDER + th);
        w->frame.x = (uint32_t)nx;
        w->frame.y = (uint32_t)ny;
        win_sync_client(w);
        paint_move_gap(w, &oldf);
        frame_paint(w); /* 只画边框/标题栏，不碰客户区；内部光标幂等 */
        cursor_paint(g_cx, g_cy, 0);
        g_layout_gen++; /* 悬停层据此跳过过期定点重绘 */
        /* 只给被腾出区域真正压住的可见窗发 EXPOSE（露出才需重画） */
        dmg.x = 0;
        dmg.y = 0;
        dmg.w = 0;
        dmg.h = 0;
        for (zi = 0; zi < g_nwin; zi++)
        {
            struct win *o = g_z[zi];

            if (o != NULL && o != w && !o->minimized &&
                frame_overlap(&o->frame, &oldf))
                evt_send_on(o, COMP_MSG_EXPOSE, &dmg, sizeof(dmg));
        }
    }
    return send_win_geom_move(w); /* 只下发几何+焦点，不带 EXPOSE */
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
            struct win *o = g_z[zi];

            if (o != NULL && o != w && !o->minimized)
                evt_send_on(o, COMP_MSG_EXPOSE, &dmg, sizeof(dmg));
        }
    }
    return send_win_geom(w);
}

/* 最小化：从绘制/命中中隐去，焦点转给下一个可见窗；任务栏标签常驻 */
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
    printf("compositor: window %lu minimized\n", w->seq);
    refocus_top();
    layout_changed();
}

/* 最大化/还原：记下还原几何，铺满桌面（任务栏以上） */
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
        printf("compositor: window %lu maximized\n", w->seq);
    }
    else
    {
        w->maximized = 0;
        w->frame = w->restore;
        if (w->frame.x + w->frame.w > g_width)
            w->frame.x = g_width > w->frame.w ? g_width - w->frame.w : 0;
        if (w->frame.y + w->frame.h > dh)
            w->frame.y = dh > w->frame.h ? dh - w->frame.h : 0;
        printf("compositor: window %lu restored\n", w->seq);
    }
    win_sync_client(w);
    layout_changed();
    send_win_geom(w);
}

/* 第 n 个任务栏标签对应的窗口：按建窗顺序链表遍历；无则返回 NULL */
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

/* 按建窗序号找窗口（悬停签名回查用）；无则返回 NULL */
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

/* 任务栏标签总数（伸缩排布用） */
int taskbar_count(void)
{
    return g_nwin;
}

/* 顶层命中：z 序从顶到底，返回窗口指针，NULL=点空（最小化窗不参与） */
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
