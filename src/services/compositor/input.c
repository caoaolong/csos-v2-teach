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
/* 桌面图标上次单击时刻（ms）：同图标 500ms 内再点即双击打开 */
static uint64_t g_desk_last_ms;
/* 拖拽/缩放节流计数：SYN 批到达即挪光标，但窗口落位每 3 批才做一次。
 * 落位目标是绝对坐标（光标-抓取偏移），跳过中间步不丢位移，
 * 松手/松键时强制落位一次，保证精确停在光标处。 */
static int g_move_coal;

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
    int need_move = 0;   /* 本批有拖动位移：循环结束后落一次位即可 */
    int need_resize = 0; /* 本批有缩放位移：同上 */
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
                    struct win *w = hit_top(g_cx, g_cy);

                    g_mbuttons |= 0x01u;
                    if (w != NULL)
                    {
                        int hit = frame_hit(w, g_cx, g_cy);
                        int cap = frame_caption_at(w, g_cx, g_cy);
                        int changed;

                        log_success("COMP", "left down @%u,%u win=%lu hit=%d\n",
                                      g_cx, g_cy, w->seq, hit);
                        /* 先 arm 再聚焦：focus 触发的重排会立刻画出按下态 */
                        if (cap >= 0)
                        {
                            g_btnwin = w;
                            g_btnid = cap;
                        }
                        else if (hit == FRAME_HIT_TITLE && !w->maximized)
                        {
                            g_dragwin = w;
                            g_drag_ox = (int)g_cx - (int)w->frame.x;
                            g_drag_oy = (int)g_cy - (int)w->frame.y;
                            g_move_coal = 2; /* 首步 SYN 即落位，免去起手延迟 */
                            log_success("COMP", "drag start off=%d,%d\n",
                                        g_drag_ox, g_drag_oy);
                        }
                        else if (FRAME_HIT_IS_RESIZE(hit) && !w->maximized)
                        {
                            g_resizewin = w;
                            g_resize_mode = hit;
                            g_move_coal = 2;
                            log_success("COMP", "resize start mode=%d\n",
                                        hit);
                        }
                        changed = win_focus_raise(w);
                        /* 已聚焦窗不重排：按下态只需定点重画标题栏，
                         * 不能整屏重绘（否则每次点击都闪一下） */
                        if (!changed && cap >= 0)
                            frame_paint_caption(w);
                    }
                    else if (in_taskbtn(g_cx, g_cy))
                    {
                        g_spawn_armed = 1;
                        repaint_taskbar(); /* 立刻画出按下态 */
                        log_success("COMP", "spawn armed @%u,%u\n",
                                    g_cx, g_cy);
                    }
                    else if (in_settings_btn(g_cx, g_cy))
                    {
                        g_settings_armed = 1;
                        repaint_taskbar(); /* 立刻画出按下态 */
                        log_success("COMP", "settings armed @%u,%u\n",
                                    g_cx, g_cy);
                    }
                    else if (desktop_icon_at(g_cx, g_cy))
                    {
                        /* 桌面图标：单击选中，同图标 500ms 内再点即双击打开 */
                        if (g_desk_sel &&
                            mevs[i].time_ms - g_desk_last_ms < DESK_DBL_MS)
                        {
                            g_desk_sel = 0;
                            repaint_desktop_icon();
                            log_success("COMP", "desktop open fm\n");
                            if (!g_spawn_pending)
                                spawn_fm();
                            else
                                log_failure("COMP", "spawn ignored\n");
                        }
                        else
                        {
                            g_desk_sel = 1;
                            repaint_desktop_icon();
                            log_success("COMP", "desktop select @%u,%u\n",
                                        g_cx, g_cy);
                        }
                        g_desk_last_ms = mevs[i].time_ms;
                    }
                    else
                    {
                        int pos = winbtn_at(g_cx, g_cy);

                        if (pos >= 0)
                        {
                            struct win *tw = taskbar_nth(pos);

                            if (tw != NULL)
                            {
                                log_success("COMP", "taskbar switch %lu\n",
                                            tw->seq);
                                win_focus_raise(tw);
                            }
                        }
                        else if (g_desk_sel)
                        {
                            /* 点桌面空白：取消图标选中 */
                            g_desk_sel = 0;
                            repaint_desktop_icon();
                        }
                    }
                }
                else
                {
                    g_mbuttons &= (uint32_t)~0x01u;
                    if (g_btnwin != NULL)
                    {
                        struct win *bw = g_btnwin;
                        int bid = g_btnid;

                        g_btnwin = NULL;
                        g_btnid = -1;
                        /* 松开时仍在同一按钮上才算点击（按下后可滑出取消） */
                        if (frame_caption_at(bw, g_cx, g_cy) == bid)
                        {
                            log_success("COMP", "caption %d on window %lu\n",
                                        bid, bw->seq);
                            if (bid == CAP_CLOSE)
                                do_close(bw); /* 窗口已释放，后面不再碰 bw */
                            else
                            {
                                if (bid == CAP_MIN)
                                    win_minimize(bw);
                                else if (bid == CAP_MAX)
                                    win_toggle_max(bw);
                                /* 最小化的窗不再绘制，常态恢复靠重排 */
                                if (!bw->minimized)
                                    frame_paint_caption(bw);
                            }
                        }
                        else
                        {
                            /* 滑出取消：恢复按钮常态 */
                            frame_paint_caption(bw);
                        }
                    }
                    else if (g_spawn_armed)
                    {
                        g_spawn_armed = 0;
                        repaint_taskbar(); /* 取消按下态 */
                        if (in_taskbtn(g_cx, g_cy) && !g_spawn_pending)
                            spawn_term();
                        else
                            log_failure("COMP", "spawn ignored\n");
                    }
                    else if (g_settings_armed)
                    {
                        g_settings_armed = 0;
                        repaint_taskbar(); /* 取消按下态 */
                        if (in_settings_btn(g_cx, g_cy) && !g_spawn_pending)
                            spawn_settings();
                        else
                            log_failure("COMP", "settings ignored\n");
                    }
                    else if (g_dragwin != NULL)
                    {
                        /* 松手即最终落位（节流可能欠了两步），再清状态 */
                        move_window(g_dragwin, (int)g_cx - g_drag_ox,
                                    (int)g_cy - g_drag_oy);
                        log_success("COMP", "drag end\n");
                        g_dragwin = NULL;
                    }
                    else if (g_resizewin != NULL)
                    {
                        if (resize_window(g_resizewin, g_resize_mode, g_cx,
                                          g_cy) != 0)
                        {
                            g_resizewin = NULL;
                            g_resize_mode = -1;
                        }
                        log_success("COMP", "resize end\n");
                        g_resizewin = NULL;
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
            if (g_btnwin != NULL &&
                (g_btnwin->minimized ||
                 frame_caption_at(g_btnwin, g_cx, g_cy) != g_btnid))
            {
                struct win *bw = g_btnwin;

                g_btnwin = NULL; /* 移出按钮，取消待点击 */
                g_btnid = -1;
                if (!bw->minimized)
                    frame_paint_caption(bw); /* 恢复常态 */
            }
            if (g_spawn_armed && !in_taskbtn(g_cx, g_cy))
            {
                g_spawn_armed = 0; /* 移出启动钮，取消待拉起 */
                repaint_taskbar();
            }
            if (g_settings_armed && !in_settings_btn(g_cx, g_cy))
            {
                g_settings_armed = 0; /* 移出设置钮，取消待拉起 */
                repaint_taskbar();
            }
            if (g_dragwin != NULL || g_resizewin != NULL)
            {
                /* 节流：光标每批都跟手，窗口落位每 3 批一次；
                 * 目标是绝对坐标，跳步不丢位移，松手另有最终落位 */
                if (++g_move_coal >= 3)
                {
                    g_move_coal = 0;
                    if (g_dragwin != NULL)
                        need_move = 1; /* 位移记下，出循环落一次位 */
                    else
                        need_resize = 1;
                }
            }
            mdx = 0;
            mdy = 0;
            mhave = 0;
        }
    }
    /* 同一批多个 SYN 只落位一次：光标已跟手，窗口随后补齐 */
    if (need_move && g_dragwin != NULL)
    {
        move_window(g_dragwin, (int)g_cx - g_drag_ox, (int)g_cy - g_drag_oy);
    }
    else if (need_resize && g_resizewin != NULL)
    {
        if (resize_window(g_resizewin, g_resize_mode, g_cx, g_cy) != 0)
        {
            g_resizewin = NULL;
            g_resize_mode = -1;
        }
    }
    /* 鼠标事件发给悬停的顶层窗；光标位置同步给它 */
    {
        struct win *hw = hit_top(g_cx, g_cy);

        if (hw != NULL && forward_events(hw, mevs, nev) != 0)
        {
            win_teardown(hw, "evt write", 1);
            refocus_top();
            layout_changed();
            return 1;
        }
        if (hw != NULL && send_cursor(hw) != 0)
        {
            win_teardown(hw, "cursor write", 1);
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

            log_success("COMP", "key '%c' (code=%u)\n",
                        ch != 0 && ch >= 32 && ch < 127 ? ch : '.',
                        (unsigned)kevs[i].code);
        }
    }
    /* 键盘发给焦点窗 */
    {
        struct win *fw = g_focus;

        if (fw != NULL && forward_events(fw, kevs, nev) != 0)
        {
            win_teardown(fw, "evt write", 1);
            refocus_top();
            layout_changed();
            return 1;
        }
    }
    return 1;
}
