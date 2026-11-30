#include "comp.h"
#include "cursor.h"
#include "frame.h"
#include <stdio.h>
#include <errno.h>
#include <unistd.h>

#define MOUSE_SPEED 2 /* 指针加速：宿主走 1 像素，guest 走 2 像素，免得够不着边 */

/* 事件缓冲放 bss（用户栈仅一页） */
static input_event_t g_mevs[32];
static input_event_t g_kevs[32];
/* 上次指针下的可交互按钮签名：变化时触发一次重绘，做出悬停反馈 */
static long g_hot_sig;

/* 鼠标轮询：SYN 分组移动光标 + 点击状态机 + 转发悬停窗。返回 1 表示有活干 */
int poll_mouse(int mfd)
{
    long r;
    long i;
    int mdx = 0;
    int mdy = 0;
    int mhave = 0;
    long nev;
    unsigned long gen0 = g_layout_gen;
    input_event_t *mevs = g_mevs;

    errno = 0;
    r = read(mfd, mevs, sizeof(g_mevs));
    if (r <= 0)
        return 0;
    nev = r / (long)sizeof(input_event_t);

    for (i = 0; i < nev; i++)
    {
        if (mevs[i].type == INPUT_EV_REL)
        {
            if (mevs[i].code == INPUT_REL_X)
            {
                mdx += mevs[i].value;
                mhave = 1;
            }
            else if (mevs[i].code == INPUT_REL_Y)
            {
                mdy += mevs[i].value;
                mhave = 1;
            }
        }
        else if (mevs[i].type == INPUT_EV_KEY)
        {
            if (mevs[i].code == INPUT_BTN_LEFT)
            {
                if (mevs[i].value)
                {
                    int wi;

                    g_mbuttons |= 0x01u;
                    wi = hit_top(g_cx, g_cy);
                    if (wi >= 0)
                    {
                        struct win *w = &g_wins[wi];
                        int hit = frame_hit(w, g_cx, g_cy);
                        int cap = frame_caption_at(w, g_cx, g_cy);
                        int changed;

                        printf("compositor: left down @%u,%u win=%d hit=%d\n",
                               g_cx, g_cy, wi, hit);
                        /* 先 arm 再聚焦：focus 触发的重排会立刻画出按下态 */
                        if (cap >= 0)
                        {
                            g_btnwin = wi;
                            g_btnid = cap;
                        }
                        else if (hit == FRAME_HIT_TITLE && !w->maximized)
                        {
                            g_dragwin = wi;
                            g_drag_ox = (int)g_cx - (int)w->frame.x;
                            g_drag_oy = (int)g_cy - (int)w->frame.y;
                            printf("compositor: drag start off=%d,%d\n",
                                   g_drag_ox, g_drag_oy);
                        }
                        else if (FRAME_HIT_IS_RESIZE(hit) && !w->maximized)
                        {
                            g_resizewin = wi;
                            g_resize_mode = hit;
                            printf("compositor: resize start mode=%d\n",
                                   hit);
                        }
                        changed = win_focus_raise(wi);
                        /* 已聚焦窗不重排：按下态只需定点重画标题栏，
                         * 不能整屏重绘（否则每次点击都闪一下） */
                        if (!changed && cap >= 0)
                            frame_paint_caption(w);
                    }
                    else if (in_taskbtn(g_cx, g_cy))
                    {
                        g_spawn_armed = 1;
                        repaint_taskbar(); /* 立刻画出按下态 */
                        printf("compositor: spawn armed @%u,%u\n",
                               g_cx, g_cy);
                    }
                    else
                    {
                        int pos = winbtn_at(g_cx, g_cy);

                        if (pos >= 0)
                        {
                            int idx = taskbar_nth(pos);

                            if (idx >= 0)
                            {
                                printf("compositor: taskbar switch %d\n",
                                       idx);
                                win_focus_raise(idx);
                            }
                        }
                    }
                }
                else
                {
                    g_mbuttons &= (uint32_t)~0x01u;
                    if (g_btnwin >= 0)
                    {
                        int bw = g_btnwin;
                        int bid = g_btnid;

                        g_btnwin = -1;
                        g_btnid = -1;
                        /* 松开时仍在同一按钮上才算点击（按下后可滑出取消） */
                        if (win_at(bw) != NULL &&
                            frame_caption_at(&g_wins[bw], g_cx, g_cy) == bid)
                        {
                            printf("compositor: caption %d on window %d\n",
                                   bid, bw);
                            if (bid == CAP_CLOSE)
                                do_close(&g_wins[bw]);
                            else if (bid == CAP_MIN)
                                win_minimize(&g_wins[bw]);
                            else if (bid == CAP_MAX)
                                win_toggle_max(&g_wins[bw]);
                        }
                        /* 按钮恢复常态（关窗/最小化后窗口可能已不在） */
                        if (win_at(bw) != NULL && !g_wins[bw].minimized)
                            frame_paint_caption(&g_wins[bw]);
                    }
                    else if (g_spawn_armed)
                    {
                        g_spawn_armed = 0;
                        repaint_taskbar(); /* 取消按下态 */
                        if (in_taskbtn(g_cx, g_cy) &&
                            g_nwin < COMP_MAX_WIN && !g_spawn_pending)
                            spawn_term();
                        else
                            printf("compositor: spawn ignored\n");
                    }
                    else if (g_dragwin >= 0)
                    {
                        printf("compositor: drag end\n");
                        g_dragwin = -1;
                    }
                    else if (g_resizewin >= 0)
                    {
                        printf("compositor: resize end\n");
                        g_resizewin = -1;
                        g_resize_mode = -1;
                    }
                }
                mhave = 1;
            }
            else if (mevs[i].code == INPUT_BTN_RIGHT)
            {
                g_mbuttons = mevs[i].value ? g_mbuttons | 0x02u
                                           : g_mbuttons & (uint32_t)~0x02u;
                mhave = 1;
            }
            else if (mevs[i].code == INPUT_BTN_MIDDLE)
            {
                g_mbuttons = mevs[i].value ? g_mbuttons | 0x04u
                                           : g_mbuttons & (uint32_t)~0x04u;
                mhave = 1;
            }
        }
        else if (mevs[i].type == INPUT_EV_SYN && mhave)
        {
            int nx = (int)g_cx + mdx * MOUSE_SPEED;
            int ny = (int)g_cy + mdy * MOUSE_SPEED;

            cursor_paint(g_cx, g_cy, 1);
            g_cx = clamp_u32(nx, g_max_x);
            g_cy = clamp_u32(ny, g_max_y);
            cursor_paint(g_cx, g_cy, 0);
            if (g_btnwin >= 0 &&
                (win_at(g_btnwin) == NULL ||
                 frame_caption_at(&g_wins[g_btnwin], g_cx, g_cy) != g_btnid))
            {
                int bw = g_btnwin;

                g_btnwin = -1; /* 移出按钮，取消待点击 */
                g_btnid = -1;
                if (win_at(bw) != NULL && !g_wins[bw].minimized)
                    frame_paint_caption(&g_wins[bw]); /* 恢复常态 */
            }
            if (g_spawn_armed && !in_taskbtn(g_cx, g_cy))
            {
                g_spawn_armed = 0; /* 移出启动钮，取消待拉起 */
                repaint_taskbar();
            }
            if (g_dragwin >= 0)
            {
                struct win *dw = win_at(g_dragwin);

                if (dw != NULL)
                    move_window(dw, (int)g_cx - g_drag_ox,
                                (int)g_cy - g_drag_oy);
                else
                    g_dragwin = -1;
            }
            else if (g_resizewin >= 0)
            {
                struct win *rw = win_at(g_resizewin);

                if (rw != NULL)
                    resize_window(rw, g_resize_mode, g_cx, g_cy);
                else
                {
                    g_resizewin = -1;
                    g_resize_mode = -1;
                }
            }
            mdx = 0;
            mdy = 0;
            mhave = 0;
        }
    }
    /* 鼠标事件发给悬停的顶层窗；光标位置同步给它 */
    {
        int hov = hit_top(g_cx, g_cy);
        struct win *hw = win_at(hov);

        if (hw != NULL && forward_events(hw, mevs, nev) != 0)
        {
            win_teardown(hov, "evt write", 1);
            refocus_top();
            layout_changed();
            return 1;
        }
        if (hw != NULL && send_cursor(hw) != 0)
        {
            win_teardown(hov, "cursor write", 1);
            refocus_top();
            layout_changed();
            return 1;
        }
    }
    /* 悬停目标变了才重绘：只补标题栏/任务栏，绝不重铺桌面（否则擦掉客户区）。
     * 若本轮发生过布局重排，整屏已由 layout_changed 重画过，跳过以免把
     * 旧焦点窗的标题栏盖到新顶窗上。 */
    {
        long sig = frame_hot_sig();

        if (sig != g_hot_sig)
        {
            long old = g_hot_sig;

            g_hot_sig = sig;
            if (g_layout_gen == gen0)
                frame_hot_repaint(old, sig);
        }
    }
    cursor_update(); /* 按当前位置重选形状（文本区 ibeam、按钮 hand 等） */
    return 1;
}

/* 键盘轮询：按下打日志，其余原样转发焦点窗。返回 1 表示有活干 */
int poll_keyboard(int kfd)
{
    long kr;
    long i;
    long nev;
    input_event_t *kevs = g_kevs;

    errno = 0;
    kr = read(kfd, kevs, sizeof(g_kevs));
    if (kr <= 0)
        return 0;
    nev = kr / (long)sizeof(input_event_t);

    for (i = 0; i < nev; i++)
    {
        if (kevs[i].type == INPUT_EV_KEY &&
            kevs[i].value == INPUT_KEY_PRESS)
        {
            char ch = input_key_to_ascii(kevs[i].code);

            printf("compositor: key '%c' (code=%u)\n",
                   ch != 0 && ch >= 32 && ch < 127 ? ch : '.',
                   (unsigned)kevs[i].code);
        }
    }
    /* 键盘发给焦点窗 */
    {
        struct win *fw = win_at(g_focus);

        if (fw != NULL && forward_events(fw, kevs, nev) != 0)
        {
            int f = g_focus;

            win_teardown(f, "evt write", 1);
            refocus_top();
            layout_changed();
            return 1;
        }
    }
    return 1;
}
