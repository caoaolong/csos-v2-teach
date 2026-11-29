#include "comp.h"
#include <stdio.h>
#include <unistd.h>

/* v2 多窗口：窗口数组 + z 序（g_z 底→顶存槽位号），rendezvous 对只做分配 */

struct win g_wins[COMP_MAX_WIN];
int g_z[COMP_MAX_WIN]; /* z 序，底→顶 */
int g_nwin;
int g_focus;         /* 聚焦槽位，-1=无 */
uint32_t g_mbuttons; /* 按键电平：bit0 左 bit1 右 bit2 中 */
int g_dragwin = -1;  /* 正在拖拽的窗口槽位（单指针） */
int g_closewin = -1; /* 关闭钮已 arm 的窗口槽位 */
int g_spawn_armed;   /* 在任务栏启动钮上按下，松开即拉起 */
int g_spawn_pending; /* 已 fork 等对端 CREATE；防连点起两个 */
int g_spawn_ttl;     /* pending 超时计数 */
int g_drag_ox;       /* 抓取点相对窗左上角偏移 */
int g_drag_oy;
unsigned long g_evt_drops;
struct win *g_curw; /* 当前服务窗口（exec_* 用它定位客户区） */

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

/* 销毁窗口：排空→关两端→摘槽→焦点/拖拽状态清理 */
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
    if (g_closewin == idx)
        g_closewin = -1;
}

void repaint_all()
{
    int zi;

    cursor_paint(g_cx, g_cy, 1); /* 藏：以下绘制不经保存区 */
    paint_desktop_rect(0, 0, g_width, g_height);
    for (zi = 0; zi < g_nwin; zi++)
    {
        struct win *w = win_at(g_z[zi]);

        if (w != NULL)
            draw_frame(w); /* 内部 hide/show 幂等，结束时光标是显的 */
    }
    cursor_paint(g_cx, g_cy, 1); /* 任务栏前再藏：frame 末尾已重显 */
    paint_taskbar();
    cursor_paint(g_cx, g_cy, 0); /* 收尾重存，全帧干净 */
}

/* 布局变化后：重排 + 给所有窗发整窗 EXPOSE（客户端重画内容） */
void layout_changed(void)
{
    comp_rect_t dmg;
    int zi;

    dmg.x = 0;
    dmg.y = 0;
    dmg.w = 0;
    dmg.h = 0;
    repaint_all();
    for (zi = 0; zi < g_nwin; zi++)
    {
        struct win *w = win_at(g_z[zi]);

        if (w != NULL)
            evt_send_on(w, COMP_MSG_EXPOSE, &dmg, sizeof(dmg));
    }
}

/* 聚焦并置顶；已是焦点且置顶则无操作 */
void win_focus_raise(int idx)
{
    struct win *w = win_at(idx);
    struct win *old;
    uint32_t one = 1;
    uint32_t zero = 0;

    if (w == NULL)
        return;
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
    layout_changed();
}

/* 焦点空了且还有窗：把焦点给顶窗（teardown 后调用，调用方统一 layout） */
void refocus_top(void)
{
    struct win *top;
    uint32_t one = 1;

    if (g_focus >= 0 || g_nwin <= 0)
        return;
    top = win_at(g_z[g_nwin - 1]);
    if (top == NULL)
        return;
    top->focused = 1;
    g_focus = g_z[g_nwin - 1];
    evt_send_on(top, COMP_MSG_FOCUS, &one, sizeof(one));
}

/* 移动窗口：重排重画，下发新几何 */
int move_window(struct win *w, int nx, int ny)
{
    /* 窗框不得压住任务栏：活动区为屏高减任务栏高 */
    uint32_t dh = g_height > taskbar_h() ? g_height - taskbar_h() : g_height;
    int max_x;
    int max_y;

    if (w == NULL || !w->used)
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
    w->win.x = w->frame.x + COMP_BORDER;
    w->win.y = w->frame.y + COMP_BORDER + title_h();
    printf("compositor: window moved to %d,%d\n", nx, ny);
    layout_changed();
    return send_win_geom(w);
}

/* 命中测试：关闭按钮返回 3，标题栏返回 1，客户区返回 2，框外返回 0 */
int hit_frame(struct win *w, uint32_t x, uint32_t y)
{
    uint32_t th = title_h();
    comp_rect_t cb;

    if (w == NULL || !w->used)
        return 0;
    if (x < w->frame.x || x >= w->frame.x + w->frame.w ||
        y < w->frame.y || y >= w->frame.y + w->frame.h)
        return 0;
    close_rect(w, &cb);
    if (x >= cb.x && x < cb.x + cb.w && y >= cb.y && y < cb.y + cb.h)
        return 3;
    if (y < w->frame.y + COMP_BORDER + th)
        return 1;
    return 2;
}

/* 顶层命中：z 序从顶到底，返回槽位号，-1=点空 */
int hit_top(uint32_t x, uint32_t y)
{
    int zi;

    for (zi = g_nwin - 1; zi >= 0; zi--)
    {
        if (hit_frame(&g_wins[g_z[zi]], x, y) != 0)
            return g_z[zi];
    }
    return -1;
}
