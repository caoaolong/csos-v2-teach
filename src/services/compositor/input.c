#include "comp.h"
#include "cursor.h"
#include "frame.h"
#include "menu.h"
#include <stdio.h>
#include <errno.h>
#include <unistd.h>

/* 1:1 映射宿主位移：整数倍加速会让奇数坐标/边缘像素永远到不了 */
#define MOUSE_SPEED 1

static input_event_t g_mevs[32];
static input_event_t g_kevs[32];
static long g_hot_sig;
static uint64_t g_desk_last_ms;
static int g_move_coal;
static uint32_t g_menu_capture_buttons;
static uint16_t g_menu_captured_key;

/* 双击桌面图标/右键 Open：按序号分派启动对应程序（序号见 comp.h 的 DESK_ICON_*） */
void desktop_open_icon(int ic)
{
    int slot = -1;

    if (ic == DESK_ICON_EXPLORER)
        slot = SPAWN_SLOT_EXPLORER;
    else if (ic == DESK_ICON_TERMINAL)
        slot = SPAWN_SLOT_TERMINAL;
    else if (ic == DESK_ICON_NOTEPAD)
        slot = SPAWN_SLOT_NOTEPAD;
    if (slot < 0)
        return;
    if (spawn_busy(slot, g_now_ms))
    {
        log_failure("COMP", "desktop icon %d still launching, click ignored\n",
                    ic);
        return;
    }
    if (slot == SPAWN_SLOT_EXPLORER)
    {
        log_success("COMP", "desktop open explorer\n");
        spawn_explorer();
    }
    else if (slot == SPAWN_SLOT_TERMINAL)
    {
        log_success("COMP", "desktop open terminal\n");
        spawn_terminal();
    }
    else
    {
        log_success("COMP", "desktop open notepad\n");
        spawn_notepad();
    }
}

/* 右键桌面：图标菜单或桌面上下文菜单；命中窗口/任务栏返回 0 */
static int open_desktop_context(uint32_t x, uint32_t y)
{
    cs_window_t *w;
    uint32_t bh = taskbar_h();
    int ic;

    if (g_height > bh && y >= g_height - bh)
        return 0;
    w = hit_top(x, y);
    if (w != NULL)
        return 0;
    if (g_settings_btn.hit(&g_settings_btn, x, y))
        return 0;
    ic = desktop_icon_at(x, y);
    if (ic >= 0)
    {
        if (g_desk_sel != ic)
        {
            g_desk_sel = ic;
            repaint_desktop_icons();
        }
        menu_open_desktop_icon(x, y, ic);
        log_success("COMP", "desktop icon menu %d @%u,%u\n", ic, x, y);
        return 1;
    }
    if (g_desk_sel >= 0)
    {
        g_desk_sel = -1;
        repaint_desktop_icons();
    }
    menu_open_desktop(x, y);
    log_success("COMP", "desktop menu @%u,%u\n", x, y);
    return 1;
}

/* 鼠标状态机 */
int poll_mouse(int mfd)
{
    long r;
    long i;
    int mdx = 0;
    int mdy = 0;
    int mhave = 0;
    long nev;
    unsigned long gen0 = g_layout_gen;
    int need_move = 0;
    int need_resize = 0;
    int swallow_evs = 0;
    int ic;
    input_event_t *mevs = g_mevs;

    errno = 0;
    /* 读取一批鼠标事件 */
    r = read(mfd, mevs, sizeof(g_mevs));
    if (r <= 0)
        return 0;
    nev = r / (long)sizeof(input_event_t);

    for (i = 0; i < nev; i++)
    {
        if (mevs[i].time_ms != 0)
            g_now_ms = mevs[i].time_ms;
        /* 鼠标相对位移事件 */
        if (mevs[i].type == INPUT_EV_REL)
        {
            /* 累加X和Y坐标 */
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
        /* 鼠标按键事件 */
        else if (mevs[i].type == INPUT_EV_KEY)
        {
            /* 鼠标左键事件 */
            if (mevs[i].code == INPUT_BTN_LEFT)
            {
                /* 鼠标左键按下 */
                if (mevs[i].value)
                {
                    /* g_mbuttons 中标记鼠标左键按下 */
                    g_mbuttons |= 0x01u;
                    if (menu_is_open())
                    {
                        (void)menu_on_button(INPUT_BTN_LEFT, 1, g_cx, g_cy);
                        g_menu_capture_buttons |= 0x01u;
                        swallow_evs = 1;
                        mhave = 1;
                        continue;
                    }
                    /* 根据点击位置找到对应窗口 */
                    cs_window_t *w = hit_top(g_cx, g_cy);
                    if (w != NULL)
                    {
                        int hit = frame_hit(w, g_cx, g_cy);
                        int cap = frame_caption_at(w, g_cx, g_cy);
                        int changed;

                        /* 点击了标题栏按钮 */
                        if (cap >= 0)
                        {
                            g_btnwin = w;
                            g_btnid = cap;
                        }
                        /* 点击了标题栏 */
                        else if (hit == FRAME_HIT_TITLE && !w->maximized)
                        {
                            g_dragwin = w;
                            g_drag_ox = (int)g_cx - (int)w->frame.x;
                            g_drag_oy = (int)g_cy - (int)w->frame.y;
                            g_move_coal = 2;
                            log_success("COMP", "drag start off=%d,%d\n",
                                        g_drag_ox, g_drag_oy);
                        }
                        /* 点击了可缩放区域 */
                        else if (FRAME_HIT_IS_RESIZE(hit) && !w->maximized)
                        {
                            g_resizewin = w;
                            g_resize_mode = hit;
                            g_move_coal = 2;
                            log_success("COMP", "resize start mode=%d\n",
                                        hit);
                        }
                        /* 窗口指定并聚焦 */
                        changed = win_focus_raise(w);
                        /* 重绘标题栏 */
                        if (!changed && cap >= 0)
                            frame_paint_caption(w);
                    }
                    /* 点击了设置按钮 */
                    else if (g_settings_btn.hit(&g_settings_btn, g_cx, g_cy))
                    {
                        g_settings_armed = 1;
                        repaint_taskbar();
                        log_success("COMP", "settings armed @%u,%u\n",
                                    g_cx, g_cy);
                    }
                    /* 点击了桌面图标 */
                    else if ((ic = desktop_icon_at(g_cx, g_cy)) >= 0)
                    {
                        if (g_desk_sel == ic &&
                            mevs[i].time_ms - g_desk_last_ms < DESK_DBL_MS)
                        {
                            g_desk_sel = -1;
                            repaint_desktop_icons();
                            desktop_open_icon(ic);
                        }
                        else
                        {
                            g_desk_sel = ic;
                            repaint_desktop_icons();
                            log_success("COMP", "desktop select %d @%u,%u\n",
                                        ic, g_cx, g_cy);
                        }
                        g_desk_last_ms = mevs[i].time_ms;
                    }
                    else
                    {
                        int pos = winbtn_at(g_cx, g_cy);

                        if (pos >= 0)
                        {
                            cs_window_t *tw = taskbar_nth(pos);

                            if (tw != NULL)
                            {
                                log_success("COMP", "taskbar switch %lu\n",
                                            tw->seq);
                                win_focus_raise(tw);
                            }
                        }
                        else if (g_desk_sel >= 0)
                        {
                            g_desk_sel = -1;
                            repaint_desktop_icons();
                        }
                    }
                }
                /* 鼠标左键抬起 */
                else
                {
                    g_mbuttons &= (uint32_t)~0x01u;
                    if (g_menu_capture_buttons & 0x01u)
                    {
                        g_menu_capture_buttons &= (uint32_t)~0x01u;
                        if (menu_is_open())
                            (void)menu_on_button(INPUT_BTN_LEFT, 0, g_cx, g_cy);
                        swallow_evs = 1;
                        mhave = 1;
                        continue;
                    }
                    if (menu_is_open())
                    {
                        (void)menu_on_button(INPUT_BTN_LEFT, 0, g_cx, g_cy);
                        swallow_evs = 1;
                        mhave = 1;
                        continue;
                    }
                    if (g_btnwin != NULL)
                    {
                        cs_window_t *bw = g_btnwin;
                        int bid = g_btnid;

                        g_btnwin = NULL;
                        g_btnid = -1;
                        /* 判断鼠标左键抬起时是否和按下时在同一个标题栏按钮上 */
                        if (frame_caption_at(bw, g_cx, g_cy) == bid)
                        {
                            switch (bid)
                            {
                            case CAP_CLOSE:
                                do_close(bw);
                                break;
                            case CAP_MIN:
                                win_minimize(bw);
                                break;
                            case CAP_MAX:
                                win_toggle_max(bw);
                                break;
                            default:
                                break;
                            }
                        }
                        else
                        {
                            /* 鼠标抬起时的位置没有在按下的按钮上则直接重绘窗口标题栏 */
                            frame_paint_caption(bw);
                        }
                    }
                    /* 鼠标左键点击设置按钮并抬起 */
                    else if (g_settings_armed)
                    {
                        int ins = g_settings_btn.hit(&g_settings_btn, g_cx, g_cy);

                        g_settings_armed = 0;
                        repaint_taskbar();
                        if (ins && !spawn_busy(SPAWN_SLOT_SETTINGS, g_now_ms))
                            spawn_settings();
                    }
                    else if (g_dragwin != NULL)
                    {
                        move_window(g_dragwin, (int)g_cx - g_drag_ox,
                                    (int)g_cy - g_drag_oy);
                        send_win_geom_move(g_dragwin); /* 最终位置必发 */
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
                        else
                        {
                            /* 最终尺寸必发；补一次 EXPOSE 让客户端整窗重画 */
                            send_win_geom_move(g_resizewin);
                            g_resizewin->expose_pending = 1;
                        }
                        log_success("COMP", "resize end\n");
                        g_resizewin = NULL;
                        g_resize_mode = -1;
                    }
                }
                mhave = 1;
            }
            /* 鼠标右键事件 */
            else if (mevs[i].code == INPUT_BTN_RIGHT)
            {
                if (mevs[i].value)
                {
                    g_mbuttons |= 0x02u;
                    if (menu_is_open())
                        menu_close();
                    if (open_desktop_context(g_cx, g_cy))
                    {
                        g_menu_capture_buttons |= 0x02u;
                        swallow_evs = 1;
                    }
                }
                else
                {
                    g_mbuttons &= (uint32_t)~0x02u;
                    if (g_menu_capture_buttons & 0x02u)
                    {
                        g_menu_capture_buttons &= (uint32_t)~0x02u;
                        swallow_evs = 1;
                    }
                    else if (menu_is_open())
                    {
                        swallow_evs = 1;
                    }
                }
                mhave = 1;
            }
            /* 鼠标中键事件 */
            else if (mevs[i].code == INPUT_BTN_MIDDLE)
            {
                g_mbuttons = mevs[i].value ? g_mbuttons | 0x04u
                                           : g_mbuttons & (uint32_t)~0x04u;
                if (menu_is_open())
                    swallow_evs = 1;
                mhave = 1;
            }
        }
        /* 同步帧结束标志 */
        else if (mevs[i].type == INPUT_EV_SYN && mhave)
        {
            int nx = (int)g_cx + mdx * MOUSE_SPEED;
            int ny = (int)g_cy + mdy * MOUSE_SPEED;

            g_cx = clamp_u32(nx, g_max_x);
            g_cy = clamp_u32(ny, g_max_y);
            g_dirty = 1; /* 光标位置变化：下一次 present 重画 overlay */
            if (menu_is_open())
            {
                (void)menu_on_motion(g_cx, g_cy);
                swallow_evs = 1;
            }
            else if (g_menu_capture_buttons != 0)
            {
                swallow_evs = 1;
            }
            if (g_btnwin != NULL &&
                (g_btnwin->minimized ||
                 frame_caption_at(g_btnwin, g_cx, g_cy) != g_btnid))
            {
                cs_window_t *bw = g_btnwin;

                g_btnwin = NULL;
                g_btnid = -1;
                if (!bw->minimized)
                    frame_paint_caption(bw);
            }
            if (g_settings_armed &&
                !g_settings_btn.hit(&g_settings_btn, g_cx, g_cy))
            {
                g_settings_armed = 0;
                repaint_taskbar();
            }
            if (g_dragwin != NULL || g_resizewin != NULL)
            {
                if (++g_move_coal >= 3)
                {
                    g_move_coal = 0;
                    if (g_dragwin != NULL)
                        need_move = 1;
                    else
                        need_resize = 1;
                }
            }
            mdx = 0;
            mdy = 0;
            mhave = 0;
        }
    }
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
    if (!swallow_evs && !menu_is_open() && g_menu_capture_buttons == 0)
    {
        cs_window_t *hw = hit_top(g_cx, g_cy);

        if (hw != NULL && forward_events(hw, mevs, nev) != 0)
        {
            win_teardown(hw, "evt write");
            refocus_top();
            layout_changed();
            return 1;
        }
        if (hw != NULL && send_cursor(hw) != 0)
        {
            win_teardown(hw, "cursor write");
            refocus_top();
            layout_changed();
            return 1;
        }
    }
    if (!swallow_evs && !menu_is_open())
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
    cursor_update();
    return 1;
}

int poll_keyboard(int kfd)
{
    long kr;
    long i;
    long nev;
    int swallow = 0;
    input_event_t *kevs = g_kevs;

    errno = 0;
    kr = read(kfd, kevs, sizeof(g_kevs));
    if (kr <= 0)
        return 0;
    nev = kr / (long)sizeof(input_event_t);

    for (i = 0; i < nev; i++)
    {
        if (kevs[i].time_ms != 0)
            g_now_ms = kevs[i].time_ms; /* 键盘事件也推进"现在"，供启动闸门超时 */
        if (kevs[i].type == INPUT_EV_KEY && menu_is_open())
        {
            if (kevs[i].value == INPUT_KEY_PRESS)
                g_menu_captured_key = kevs[i].code;
            else if (kevs[i].code == g_menu_captured_key)
                g_menu_captured_key = 0;
            (void)menu_on_key(kevs[i].code, kevs[i].value);
            swallow = 1;
            continue;
        }
        if (kevs[i].type == INPUT_EV_KEY && g_menu_captured_key != 0 &&
            kevs[i].value == INPUT_KEY_RELEASE &&
            kevs[i].code == g_menu_captured_key)
        {
            g_menu_captured_key = 0;
            swallow = 1;
            continue;
        }
        if (kevs[i].type == INPUT_EV_KEY &&
            kevs[i].value == INPUT_KEY_PRESS)
        {
            char ch = input_key_to_ascii(kevs[i].code);

            log_success("COMP", "key '%c' (code=%u)\n",
                        ch != 0 && ch >= 32 && ch < 127 ? ch : '.',
                        (unsigned)kevs[i].code);
        }
    }
    if (!swallow)
    {
        cs_window_t *fw = g_focus;

        if (fw != NULL && forward_events(fw, kevs, nev) != 0)
        {
            win_teardown(fw, "evt write");
            refocus_top();
            layout_changed();
            return 1;
        }
    }
    return 1;
}
