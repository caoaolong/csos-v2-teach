#include "comp.h"
#include "calendar.h"
#include "cursor.h"
#include "frame.h"
#include "ime.h"
#include "menu.h"
#include <stdio.h>
#include <errno.h>
#include <stdlib.h>
#include <unistd.h>

#define MOUSE_SPEED_NUM 3
#define MOUSE_SPEED_DEN 2

static input_event_t g_mevs[32];
static input_event_t g_kevs[32];
static long g_hot_sig;
static uint64_t g_desk_last_ms;
static int g_desk_last_ic = -1;
static int g_move_coal;
static uint32_t g_menu_capture_buttons;
static uint16_t g_menu_captured_key;
static int g_desk_press_ic = -1;
static uint32_t g_desk_press_x;
static uint32_t g_desk_press_y;
static int g_desk_dragging;
static int g_desk_band_press;
static int g_desk_band_active;
static uint32_t g_desk_band_x0;
static uint32_t g_desk_band_y0;
static int g_title_last_seq;
static uint64_t g_title_last_ms;
static comp_rect_t g_drag_orig_rect;
static int g_kbd_alt;
static int g_kbd_shift;
static int g_kbd_shift_bits;
static int g_kbd_shift_tap;
static int g_kbd_ctrl;

#define WIN_DBL_MS 500u
#define SNAP_EDGE 6

static int iabs_diff(int a, int b)
{
    return a > b ? a - b : b - a;
}

int desktop_band_rect(comp_rect_t *r)
{
    uint32_t x0;
    uint32_t y0;
    uint32_t x1;
    uint32_t y1;

    if (r == NULL || !g_desk_band_active)
        return 0;
    x0 = g_desk_band_x0 < g_compositor.renderer.cx ? g_desk_band_x0 : g_compositor.renderer.cx;
    y0 = g_desk_band_y0 < g_compositor.renderer.cy ? g_desk_band_y0 : g_compositor.renderer.cy;
    x1 = g_desk_band_x0 > g_compositor.renderer.cx ? g_desk_band_x0 : g_compositor.renderer.cx;
    y1 = g_desk_band_y0 > g_compositor.renderer.cy ? g_desk_band_y0 : g_compositor.renderer.cy;
    if (x1 >= g_compositor.renderer.width)
        x1 = g_compositor.renderer.width > 0 ? g_compositor.renderer.width - 1 : 0;
    if (y1 >= g_compositor.renderer.height)
        y1 = g_compositor.renderer.height > 0 ? g_compositor.renderer.height - 1 : 0;
    r->x = x0;
    r->y = y0;
    r->w = x1 - x0 + 1;
    r->h = y1 - y0 + 1;
    return 1;
}

/* 右键桌面：图标菜单或桌面上下文菜单；命中窗口/任务栏返回 0 */
static int open_desktop_context(uint32_t x, uint32_t y)
{
    cs_window_t *w;
    uint32_t bh = g_compositor.taskbar.height(&g_compositor.taskbar);
    int ic;

    if (g_compositor.renderer.height > bh && y >= g_compositor.renderer.height - bh)
        return 0;
    w = g_compositor.desktop.hit_test(&g_compositor.desktop, x, y);
    if (w != NULL)
        return 0;
    if (g_compositor.taskbar.settings_hit(&g_compositor.taskbar, x, y))
        return 0;
    ic = g_compositor.desktop.icon_at(&g_compositor.desktop, x, y);
    if (ic >= 0)
    {
        if (!g_compositor.desktop.is_selected(&g_compositor.desktop, ic))
        {
            g_compositor.desktop.select_one(&g_compositor.desktop, ic);
            repaint_desktop_icons();
        }
        menu_open_desktop_icon(x, y, ic);
        log_success("COMP", "desktop icon menu %d @%u,%u\n", ic, x, y);
        return 1;
    }
    if (g_compositor.desktop.selected_count(&g_compositor.desktop) > 0)
    {
        g_compositor.desktop.clear_selection(&g_compositor.desktop);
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
    /* 跨 read 批次保存未配对的 REL/SYN：32 事件读取边界可能切在包中间，
     * 若每次调用清零会丢掉半包位移，快速移到屏幕边缘时永远差最后几像素 */
    static int mdx;
    static int mdy;
    static int mhave;
    static int mx_acc;
    static int my_acc;
    long nev;
    unsigned long gen0 = g_compositor.desktop.layout_generation;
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

    if (g_compositor.login.is_active(&g_compositor.login))
    {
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
            else if (mevs[i].type == INPUT_EV_KEY &&
                     mevs[i].code == INPUT_BTN_LEFT && mevs[i].value)
            {
                g_compositor.login.on_click(&g_compositor.login,
                                            g_compositor.renderer.cx,
                                            g_compositor.renderer.cy);
            }
            else if (mevs[i].type == INPUT_EV_SYN && mhave)
            {
                int sx = 0;
                int sy = 0;

                if (mdx != 0)
                {
                    mx_acc += mdx * MOUSE_SPEED_NUM;
                    sx = mx_acc / MOUSE_SPEED_DEN;
                    mx_acc -= sx * MOUSE_SPEED_DEN;
                }
                if (mdy != 0)
                {
                    my_acc += mdy * MOUSE_SPEED_NUM;
                    sy = my_acc / MOUSE_SPEED_DEN;
                    my_acc -= sy * MOUSE_SPEED_DEN;
                }
                g_compositor.renderer.cx = clamp_u32(
                    (int)g_compositor.renderer.cx + sx,
                    g_compositor.renderer.max_x);
                g_compositor.renderer.cy = clamp_u32(
                    (int)g_compositor.renderer.cy + sy,
                    g_compositor.renderer.max_y);
                g_compositor.renderer.dirty = 1;
                g_compositor.login.on_motion(&g_compositor.login,
                                             g_compositor.renderer.cx,
                                             g_compositor.renderer.cy);
                mdx = 0;
                mdy = 0;
                mhave = 0;
            }
        }
        g_compositor.cursor.update(&g_compositor.cursor);
        return 1;
    }

    for (i = 0; i < nev; i++)
    {
        if (mevs[i].time_ms != 0)
            g_compositor.desktop.now_ms = mevs[i].time_ms;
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
                    /* g_compositor.desktop.mouse_buttons 中标记鼠标左键按下 */
                    g_compositor.desktop.mouse_buttons |= 0x01u;
                    ime_cancel_composition();
                    if (menu_is_open())
                    {
                        (void)menu_on_button(INPUT_BTN_LEFT, 1, g_compositor.renderer.cx, g_compositor.renderer.cy);
                        g_menu_capture_buttons |= 0x01u;
                        swallow_evs = 1;
                        mhave = 1;
                        continue;
                    }
                    if (calendar_active())
                    {
                        (void)calendar_on_click(g_compositor.renderer.cx, g_compositor.renderer.cy);
                        g_menu_capture_buttons |= 0x01u;
                        g_compositor.taskbar.repaint(&g_compositor.taskbar);
                        swallow_evs = 1;
                        mhave = 1;
                        continue;
                    }
                    if (g_compositor.startmenu.active(&g_compositor.startmenu))
                    {
                        (void)g_compositor.startmenu.on_click(&g_compositor.startmenu, g_compositor.renderer.cx, g_compositor.renderer.cy);
                        if (!g_compositor.startmenu.active(&g_compositor.startmenu))
                            ime_cancel_composition();
                        g_menu_capture_buttons |= 0x01u;
                        g_compositor.taskbar.repaint(&g_compositor.taskbar);
                        swallow_evs = 1;
                        mhave = 1;
                        continue;
                    }
                    if (g_compositor.desktop.rename_active(&g_compositor.desktop))
                    {
                        (void)g_compositor.desktop.rename_commit(&g_compositor.desktop);
                        ime_cancel_composition();
                        repaint_desktop_icons();
                    }
                    g_desk_press_ic = -1;
                    g_desk_dragging = 0;
                    g_desk_band_press = 0;
                    g_desk_band_active = 0;
                    /* 根据点击位置找到对应窗口 */
                    cs_window_t *w = g_compositor.desktop.hit_test(&g_compositor.desktop, g_compositor.renderer.cx, g_compositor.renderer.cy);
                    if (w != NULL)
                    {
                        int hit = frame_hit(w, g_compositor.renderer.cx, g_compositor.renderer.cy);
                        int cap = frame_caption_at(w, g_compositor.renderer.cx, g_compositor.renderer.cy);
                        int changed;

                        /* 点击了标题栏按钮 */
                        if (cap >= 0)
                        {
                            g_compositor.desktop.button_window = w;
                            g_compositor.desktop.button_id = cap;
                        }
                        /* 点击了标题栏：双击最大化/还原，单击开始拖动 */
                        else if (hit == FRAME_HIT_TITLE)
                        {
                            if (g_title_last_seq == (int)w->seq &&
                                mevs[i].time_ms - g_title_last_ms <
                                    WIN_DBL_MS)
                            {
                                g_title_last_seq = 0;
                                g_compositor.desktop.drag_window = NULL;
                                win_toggle_max(w);
                                log_success("COMP", "window %lu title dblclick\n",
                                            w->seq);
                            }
                            else
                            {
                                g_title_last_seq = (int)w->seq;
                                g_title_last_ms = mevs[i].time_ms;
                                if (!w->maximized)
                                {
                                    g_compositor.desktop.drag_window = w;
                                    g_compositor.desktop.drag_offset_x = (int)g_compositor.renderer.cx - (int)w->frame.x;
                                    g_compositor.desktop.drag_offset_y = (int)g_compositor.renderer.cy - (int)w->frame.y;
                                    g_drag_orig_rect = w->frame;
                                    g_move_coal = 2;
                                    log_success("COMP",
                                                "drag start off=%d,%d\n",
                                                g_compositor.desktop.drag_offset_x, g_compositor.desktop.drag_offset_y);
                                }
                            }
                        }
                        /* 点击了可缩放区域 */
                        else if (FRAME_HIT_IS_RESIZE(hit) && !w->maximized)
                        {
                            g_compositor.desktop.resize_window = w;
                            g_compositor.desktop.resize_mode = hit;
                            g_move_coal = 2;
                            log_success("COMP", "resize start mode=%d\n",
                                        hit);
                        }
                        /* 窗口指定并聚焦 */
                        changed = g_compositor.desktop.focus_raise(&g_compositor.desktop, w);
                        /* 重绘标题栏 */
                        if (!changed && cap >= 0)
                            frame_paint_caption(w);
                    }
                    /* 点击了开始按钮 */
                    else if (g_compositor.taskbar.start_hit(&g_compositor.taskbar, g_compositor.renderer.cx, g_compositor.renderer.cy))
                    {
                        g_compositor.startmenu.toggle(&g_compositor.startmenu);
                        g_compositor.taskbar.repaint(&g_compositor.taskbar);
                        g_menu_capture_buttons |= 0x01u;
                        swallow_evs = 1;
                        mhave = 1;
                        continue;
                    }
                    /* 点击了输入法模式指示 */
                    else if (g_compositor.taskbar.ime_hit(&g_compositor.taskbar, g_compositor.renderer.cx, g_compositor.renderer.cy))
                    {
                        ime_toggle();
                        g_compositor.taskbar.repaint(&g_compositor.taskbar);
                        g_menu_capture_buttons |= 0x01u;
                        swallow_evs = 1;
                        mhave = 1;
                        continue;
                    }
                    else if (g_compositor.taskbar.tray_hit(&g_compositor.taskbar, TRAY_BTN_VOLUME, g_compositor.renderer.cx, g_compositor.renderer.cy))
                    {
                        g_compositor.taskbar.toggle_volume(&g_compositor.taskbar);
                        g_compositor.taskbar.repaint(&g_compositor.taskbar);
                        g_menu_capture_buttons |= 0x01u;
                        swallow_evs = 1;
                        mhave = 1;
                        continue;
                    }
                    else if (g_compositor.taskbar.tray_hit(&g_compositor.taskbar, TRAY_BTN_CHEVRON, g_compositor.renderer.cx, g_compositor.renderer.cy))
                    {
                        menu_open_taskbar(g_compositor.renderer.cx, g_compositor.renderer.cy);
                        g_menu_capture_buttons |= 0x01u;
                        swallow_evs = 1;
                        mhave = 1;
                        continue;
                    }
                    else if (g_compositor.taskbar.tray_hit(&g_compositor.taskbar, TRAY_BTN_WIFI, g_compositor.renderer.cx, g_compositor.renderer.cy) ||
                             g_compositor.taskbar.tray_hit(&g_compositor.taskbar, TRAY_BTN_LANG, g_compositor.renderer.cx, g_compositor.renderer.cy) ||
                             g_compositor.taskbar.tray_hit(&g_compositor.taskbar, TRAY_BTN_BATTERY, g_compositor.renderer.cx, g_compositor.renderer.cy))
                    {
                        g_menu_capture_buttons |= 0x01u;
                        swallow_evs = 1;
                        mhave = 1;
                        continue;
                    }
                    else if (g_compositor.taskbar.clock_hit(&g_compositor.taskbar, g_compositor.renderer.cx, g_compositor.renderer.cy))
                    {
                        calendar_toggle();
                        g_compositor.taskbar.repaint(&g_compositor.taskbar);
                        g_menu_capture_buttons |= 0x01u;
                        swallow_evs = 1;
                        mhave = 1;
                        continue;
                    }
                    /* 点击了设置按钮 */
                    else if (g_compositor.taskbar.settings_hit(&g_compositor.taskbar, g_compositor.renderer.cx, g_compositor.renderer.cy))
                    {
                        g_compositor.desktop.settings_armed = 1;
                        g_compositor.taskbar.repaint(&g_compositor.taskbar);
                        log_success("COMP", "settings armed @%u,%u\n",
                                    g_compositor.renderer.cx, g_compositor.renderer.cy);
                    }
                    /* 点击了桌面图标 */
                    else if ((ic = g_compositor.desktop.icon_at(&g_compositor.desktop, g_compositor.renderer.cx, g_compositor.renderer.cy)) >= 0)
                    {
                        if (!g_compositor.desktop.is_selected(&g_compositor.desktop, ic))
                        {
                            g_compositor.desktop.select_one(&g_compositor.desktop, ic);
                            repaint_desktop_icons();
                            log_success("COMP", "desktop select %d @%u,%u\n",
                                        ic, g_compositor.renderer.cx, g_compositor.renderer.cy);
                        }
                        g_desk_press_ic = ic;
                        g_desk_press_x = g_compositor.renderer.cx;
                        g_desk_press_y = g_compositor.renderer.cy;
                    }
                    else
                    {
                        int pos = g_compositor.taskbar.win_at(&g_compositor.taskbar, g_compositor.renderer.cx, g_compositor.renderer.cy);
                        uint32_t bh = g_compositor.taskbar.height(&g_compositor.taskbar);

                        if (pos >= 0)
                        {
                            cs_window_t *tw = g_compositor.taskbar.window_nth(&g_compositor.taskbar, pos);

                            if (tw != NULL)
                            {
                                if (tw == g_compositor.desktop.focused_window && tw->focused &&
                                    !tw->minimized)
                                {
                                    log_success("COMP",
                                                "taskbar minimize %lu\n",
                                                tw->seq);
                                    win_minimize(tw);
                                }
                                else
                                {
                                    log_success("COMP",
                                                "taskbar switch %lu\n",
                                                tw->seq);
                                    g_compositor.desktop.focus_raise(&g_compositor.desktop, tw);
                                }
                            }
                        }
                        else if (g_compositor.renderer.height > bh && g_compositor.renderer.cy < g_compositor.renderer.height - bh)
                        {
                            if (g_compositor.desktop.selected_count(&g_compositor.desktop) > 0)
                            {
                                g_compositor.desktop.clear_selection(&g_compositor.desktop);
                                repaint_desktop_icons();
                            }
                            g_desk_band_press = 1;
                            g_desk_band_x0 = g_compositor.renderer.cx;
                            g_desk_band_y0 = g_compositor.renderer.cy;
                        }
                        else if (g_compositor.desktop.selected_count(&g_compositor.desktop) > 0)
                        {
                            g_compositor.desktop.clear_selection(&g_compositor.desktop);
                            repaint_desktop_icons();
                        }
                    }
                }
                /* 鼠标左键抬起 */
                else
                {
                    g_compositor.desktop.mouse_buttons &= (uint32_t)~0x01u;
                    if (g_menu_capture_buttons & 0x01u)
                    {
                        g_menu_capture_buttons &= (uint32_t)~0x01u;
                        if (menu_is_open())
                            (void)menu_on_button(INPUT_BTN_LEFT, 0, g_compositor.renderer.cx, g_compositor.renderer.cy);
                        swallow_evs = 1;
                        mhave = 1;
                        continue;
                    }
                    if (menu_is_open())
                    {
                        (void)menu_on_button(INPUT_BTN_LEFT, 0, g_compositor.renderer.cx, g_compositor.renderer.cy);
                        swallow_evs = 1;
                        mhave = 1;
                        continue;
                    }
                    if (g_desk_dragging)
                    {
                        g_desk_dragging = 0;
                        g_compositor.desktop.drag_end(&g_compositor.desktop);
                        repaint_desktop_icons();
                        log_success("COMP", "desktop drag end\n");
                        g_desk_press_ic = -1;
                        swallow_evs = 1;
                        mhave = 1;
                        continue;
                    }
                    if (g_desk_band_press)
                    {
                        g_desk_band_press = 0;
                        if (g_desk_band_active)
                        {
                            int cnt;

                            g_desk_band_active = 0;
                            cnt = g_compositor.desktop.select_band(
                                &g_compositor.desktop, g_desk_band_x0,
                                g_desk_band_y0, g_compositor.renderer.cx, g_compositor.renderer.cy);
                            repaint_desktop_icons();
                            log_success("COMP", "desktop band select %d\n",
                                        cnt);
                        }
                        g_compositor.renderer.dirty = 1;
                        swallow_evs = 1;
                        mhave = 1;
                        continue;
                    }
                    if (g_desk_press_ic >= 0)
                    {
                        int pic = g_desk_press_ic;

                        g_desk_press_ic = -1;
                        if (g_desk_last_ic == pic &&
                            mevs[i].time_ms - g_desk_last_ms < DESK_DBL_MS)
                        {
                            g_desk_last_ic = -1;
                            g_compositor.desktop.clear_selection(&g_compositor.desktop);
                            repaint_desktop_icons();
                            g_compositor.desktop.open_item(&g_compositor.desktop, pic);
                        }
                        else
                        {
                            g_desk_last_ic = pic;
                            g_desk_last_ms = mevs[i].time_ms;
                        }
                        swallow_evs = 1;
                        mhave = 1;
                        continue;
                    }
                    if (g_compositor.desktop.button_window != NULL)
                    {
                        cs_window_t *bw = g_compositor.desktop.button_window;
                        int bid = g_compositor.desktop.button_id;

                        g_compositor.desktop.button_window = NULL;
                        g_compositor.desktop.button_id = -1;
                        /* 判断鼠标左键抬起时是否和按下时在同一个标题栏按钮上 */
                        if (frame_caption_at(bw, g_compositor.renderer.cx, g_compositor.renderer.cy) == bid)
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
                    else if (g_compositor.desktop.settings_armed)
                    {
                        int ins = g_compositor.taskbar.settings_hit(&g_compositor.taskbar, g_compositor.renderer.cx, g_compositor.renderer.cy);

                        g_compositor.desktop.settings_armed = 0;
                        g_compositor.taskbar.repaint(&g_compositor.taskbar);
                        if (ins && !g_compositor.ipc.spawn_busy(&g_compositor.ipc, SPAWN_SLOT_SETTINGS, g_compositor.desktop.now_ms))
                            g_compositor.ipc.spawn_settings(&g_compositor.ipc);
                    }
                    else if (g_compositor.desktop.drag_window != NULL)
                    {
                        cs_window_t *dw = g_compositor.desktop.drag_window;
                        int snapped = 0;

                        g_compositor.desktop.drag_window = NULL;
                        if ((int)g_compositor.renderer.cx <= SNAP_EDGE)
                            snapped = win_snap_window(dw, WIN_SNAP_LEFT,
                                                      &g_drag_orig_rect);
                        else if ((int)g_compositor.renderer.cx + SNAP_EDGE >= (int)g_compositor.renderer.width)
                            snapped = win_snap_window(dw, WIN_SNAP_RIGHT,
                                                      &g_drag_orig_rect);
                        else if ((int)g_compositor.renderer.cy <= SNAP_EDGE)
                            snapped = win_snap_window(dw, WIN_SNAP_MAX,
                                                      &g_drag_orig_rect);
                        if (!snapped)
                        {
                            move_window(dw, (int)g_compositor.renderer.cx - g_compositor.desktop.drag_offset_x,
                                        (int)g_compositor.renderer.cy - g_compositor.desktop.drag_offset_y);
                            send_win_geom_move(dw); /* 最终位置必发 */
                        }
                        log_success("COMP", "drag end\n");
                    }
                    else if (g_compositor.desktop.resize_window != NULL)
                    {
                        if (resize_window(g_compositor.desktop.resize_window, g_compositor.desktop.resize_mode, g_compositor.renderer.cx,
                                          g_compositor.renderer.cy) != 0)
                        {
                            g_compositor.desktop.resize_window = NULL;
                            g_compositor.desktop.resize_mode = -1;
                        }
                        else
                        {
                            /* 最终尺寸必发；补一次 EXPOSE 让客户端整窗重画 */
                            send_win_geom_move(g_compositor.desktop.resize_window);
                            g_compositor.desktop.resize_window->expose_pending = 1;
                        }
                        log_success("COMP", "resize end\n");
                        g_compositor.desktop.resize_window = NULL;
                        g_compositor.desktop.resize_mode = -1;
                    }
                }
                mhave = 1;
            }
            /* 鼠标右键事件 */
            else if (mevs[i].code == INPUT_BTN_RIGHT)
            {
                if (mevs[i].value)
                {
                    uint32_t bh = g_compositor.taskbar.height(&g_compositor.taskbar);

                    g_compositor.desktop.mouse_buttons |= 0x02u;
                    ime_cancel_composition();
                    if (menu_is_open())
                        menu_close();
                    if (g_compositor.startmenu.active(&g_compositor.startmenu))
                    {
                        g_compositor.startmenu.close(&g_compositor.startmenu);
                        ime_cancel_composition();
                        g_compositor.taskbar.repaint(&g_compositor.taskbar);
                    }
                    if (calendar_active())
                    {
                        calendar_close();
                        g_compositor.taskbar.repaint(&g_compositor.taskbar);
                    }
                    if (g_compositor.desktop.rename_active(&g_compositor.desktop))
                    {
                        (void)g_compositor.desktop.rename_commit(&g_compositor.desktop);
                        ime_cancel_composition();
                        repaint_desktop_icons();
                    }
                    g_desk_press_ic = -1;
                    g_desk_band_press = 0;
                    g_desk_band_active = 0;
                    g_desk_dragging = 0;
                    if (g_compositor.renderer.height > bh && g_compositor.renderer.cy >= g_compositor.renderer.height - bh)
                    {
                        menu_open_taskbar(g_compositor.renderer.cx, g_compositor.renderer.cy);
                        g_menu_capture_buttons |= 0x02u;
                        swallow_evs = 1;
                        log_success("COMP", "taskbar menu @%u,%u\n", g_compositor.renderer.cx,
                                    g_compositor.renderer.cy);
                    }
                    else if (open_desktop_context(g_compositor.renderer.cx, g_compositor.renderer.cy))
                    {
                        g_menu_capture_buttons |= 0x02u;
                        swallow_evs = 1;
                    }
                }
                else
                {
                    g_compositor.desktop.mouse_buttons &= (uint32_t)~0x02u;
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
                g_compositor.desktop.mouse_buttons = mevs[i].value ? g_compositor.desktop.mouse_buttons | 0x04u
                                           : g_compositor.desktop.mouse_buttons & (uint32_t)~0x04u;
                if (menu_is_open())
                    swallow_evs = 1;
                mhave = 1;
            }
        }
        /* 同步帧结束标志 */
        else if (mevs[i].type == INPUT_EV_SYN && mhave)
        {
            int sx = 0;
            int sy = 0;
            int nx;
            int ny;

            if (mdx != 0)
            {
                mx_acc += mdx * MOUSE_SPEED_NUM;
                sx = mx_acc / MOUSE_SPEED_DEN;
                mx_acc -= sx * MOUSE_SPEED_DEN;
            }
            if (mdy != 0)
            {
                my_acc += mdy * MOUSE_SPEED_NUM;
                sy = my_acc / MOUSE_SPEED_DEN;
                my_acc -= sy * MOUSE_SPEED_DEN;
            }
            nx = (int)g_compositor.renderer.cx + sx;
            ny = (int)g_compositor.renderer.cy + sy;

            g_compositor.renderer.cx = clamp_u32(nx, g_compositor.renderer.max_x);
            g_compositor.renderer.cy = clamp_u32(ny, g_compositor.renderer.max_y);
            g_compositor.renderer.dirty = 1; /* 光标位置变化：下一次 present 重画 overlay */
            if (g_compositor.desktop.mouse_buttons & 0x01u)
            {
                if (g_desk_press_ic >= 0 && !g_desk_dragging)
                {
                    if (iabs_diff((int)g_compositor.renderer.cx, (int)g_desk_press_x) >= 4 ||
                        iabs_diff((int)g_compositor.renderer.cy, (int)g_desk_press_y) >= 4)
                    {
                        if (g_compositor.desktop.drag_start(
                                &g_compositor.desktop, g_desk_press_ic,
                                g_desk_press_x, g_desk_press_y))
                        {
                            g_desk_dragging = 1;
                            log_success("COMP", "desktop drag start %d\n",
                                        g_desk_press_ic);
                        }
                    }
                }
                if (g_desk_dragging)
                {
                    if (g_compositor.desktop.drag_move(&g_compositor.desktop, g_compositor.renderer.cx, g_compositor.renderer.cy))
                        repaint_desktop_icons();
                    swallow_evs = 1;
                }
                if (g_desk_band_press)
                {
                    if (!g_desk_band_active &&
                        (iabs_diff((int)g_compositor.renderer.cx, (int)g_desk_band_x0) >= 4 ||
                         iabs_diff((int)g_compositor.renderer.cy, (int)g_desk_band_y0) >= 4))
                        g_desk_band_active = 1;
                    if (g_desk_band_active)
                        swallow_evs = 1;
                }
            }
            if (menu_is_open())
            {
                (void)menu_on_motion(g_compositor.renderer.cx, g_compositor.renderer.cy);
                swallow_evs = 1;
            }
            else if (g_compositor.startmenu.active(&g_compositor.startmenu))
            {
                (void)g_compositor.startmenu.on_motion(&g_compositor.startmenu, g_compositor.renderer.cx, g_compositor.renderer.cy);
                swallow_evs = 1;
            }
            else if (calendar_active())
            {
                (void)calendar_on_motion(g_compositor.renderer.cx, g_compositor.renderer.cy);
                swallow_evs = 1;
            }
            else if (g_menu_capture_buttons != 0)
            {
                swallow_evs = 1;
            }
            if (g_compositor.desktop.button_window != NULL &&
                (g_compositor.desktop.button_window->minimized ||
                 frame_caption_at(g_compositor.desktop.button_window, g_compositor.renderer.cx, g_compositor.renderer.cy) != g_compositor.desktop.button_id))
            {
                cs_window_t *bw = g_compositor.desktop.button_window;

                g_compositor.desktop.button_window = NULL;
                g_compositor.desktop.button_id = -1;
                if (!bw->minimized)
                    frame_paint_caption(bw);
            }
            if (g_compositor.desktop.settings_armed &&
                !g_compositor.taskbar.settings_hit(&g_compositor.taskbar, g_compositor.renderer.cx, g_compositor.renderer.cy))
            {
                g_compositor.desktop.settings_armed = 0;
                g_compositor.taskbar.repaint(&g_compositor.taskbar);
            }
            if (g_compositor.desktop.drag_window != NULL || g_compositor.desktop.resize_window != NULL)
            {
                if (++g_move_coal >= 3)
                {
                    g_move_coal = 0;
                    if (g_compositor.desktop.drag_window != NULL)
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
    if (need_move && g_compositor.desktop.drag_window != NULL)
    {
        move_window(g_compositor.desktop.drag_window, (int)g_compositor.renderer.cx - g_compositor.desktop.drag_offset_x, (int)g_compositor.renderer.cy - g_compositor.desktop.drag_offset_y);
    }
    else if (need_resize && g_compositor.desktop.resize_window != NULL)
    {
        if (resize_window(g_compositor.desktop.resize_window, g_compositor.desktop.resize_mode, g_compositor.renderer.cx, g_compositor.renderer.cy) != 0)
        {
            g_compositor.desktop.resize_window = NULL;
            g_compositor.desktop.resize_mode = -1;
        }
    }
    if (!swallow_evs && !menu_is_open() && !g_compositor.startmenu.active(&g_compositor.startmenu) &&
        !calendar_active() && g_menu_capture_buttons == 0 &&
        !g_desk_dragging && !g_desk_band_active)
    {
        cs_window_t *hw = g_compositor.desktop.hit_test(&g_compositor.desktop, g_compositor.renderer.cx, g_compositor.renderer.cy);

        if (hw != NULL && forward_events(hw, mevs, nev) != 0)
        {
            win_teardown(hw, "evt write");
            g_compositor.desktop.refocus_top(&g_compositor.desktop);
            layout_changed();
            return 1;
        }
        if (hw != NULL && send_cursor(hw) != 0)
        {
            win_teardown(hw, "cursor write");
            g_compositor.desktop.refocus_top(&g_compositor.desktop);
            layout_changed();
            return 1;
        }
    }
    if (!swallow_evs && !menu_is_open() && !g_compositor.startmenu.active(&g_compositor.startmenu) &&
        !calendar_active() && !g_desk_dragging && !g_desk_band_active &&
        !g_compositor.desktop.rename_active(&g_compositor.desktop))
    {
        long sig = frame_hot_sig();

        if (sig != g_hot_sig)
        {
            long old = g_hot_sig;

            g_hot_sig = sig;
            if (g_compositor.desktop.layout_generation == gen0)
                frame_hot_repaint(old, sig);
        }
    }
    g_compositor.cursor.update(&g_compositor.cursor);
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

    if (g_compositor.login.is_active(&g_compositor.login))
    {
        for (i = 0; i < nev; i++)
        {
            if (kevs[i].type != INPUT_EV_KEY)
                continue;
            if (kevs[i].code == INPUT_KEY_LEFTCTRL ||
                kevs[i].code == INPUT_KEY_RIGHTCTRL)
                g_kbd_ctrl = kevs[i].value ? 1 : 0;
            else if (kevs[i].code == INPUT_KEY_LEFTALT ||
                     kevs[i].code == INPUT_KEY_RIGHTALT)
                g_kbd_alt = kevs[i].value ? 1 : 0;
            else if (kevs[i].code == INPUT_KEY_LEFTSHIFT ||
                     kevs[i].code == INPUT_KEY_RIGHTSHIFT)
            {
                int bit = kevs[i].code == INPUT_KEY_LEFTSHIFT ? 1 : 2;

                if (kevs[i].value == INPUT_KEY_PRESS)
                    g_kbd_shift_bits |= bit;
                else if (kevs[i].value == INPUT_KEY_RELEASE)
                    g_kbd_shift_bits &= ~bit;
                g_kbd_shift = g_kbd_shift_bits != 0;
            }
            g_compositor.login.on_key(&g_compositor.login,
                                      kevs[i].code, kevs[i].value);
        }
        return 1;
    }

    for (i = 0; i < nev; i++)
    {
        if (kevs[i].time_ms != 0)
            g_compositor.desktop.now_ms = kevs[i].time_ms; /* 键盘事件也推进"现在"，供启动闸门超时 */
        if (kevs[i].type == INPUT_EV_KEY)
        {
            uint16_t kc = kevs[i].code;
            int kv = kevs[i].value;

            if (kc == INPUT_KEY_LEFTSHIFT || kc == INPUT_KEY_RIGHTSHIFT)
            {
                int bit = kc == INPUT_KEY_LEFTSHIFT ? 1 : 2;

                if (kv == INPUT_KEY_PRESS)
                {
                    if (g_kbd_shift_bits == 0)
                        g_kbd_shift_tap = 1;
                    g_kbd_shift_bits |= bit;
                    g_kbd_shift = 1;
                }
                else if (kv == INPUT_KEY_RELEASE)
                {
                    g_kbd_shift_bits &= ~bit;
                    if (g_kbd_shift_bits == 0)
                    {
                        g_kbd_shift = 0;
                        /* Shift 单击（期间未按其他键）切换中英文输入法 */
                        if (g_kbd_shift_tap && !g_kbd_ctrl && !g_kbd_alt &&
                            !g_compositor.switcher.active(&g_compositor.switcher))
                        {
                            ime_toggle();
                            g_compositor.taskbar.repaint(&g_compositor.taskbar);
                        }
                        g_kbd_shift_tap = 0;
                    }
                }
            }
            else if (kv == INPUT_KEY_PRESS)
            {
                /* Shift 与其他键组合时视为修饰键，不触发切换 */
                g_kbd_shift_tap = 0;
            }
            if (kc == INPUT_KEY_LEFTCTRL || kc == INPUT_KEY_RIGHTCTRL)
                g_kbd_ctrl = kv ? 1 : 0;
            if (kc == INPUT_KEY_LEFTALT || kc == INPUT_KEY_RIGHTALT)
            {
                if (kv)
                    g_kbd_alt = 1;
                else
                {
                    g_kbd_alt = 0;
                    if (g_compositor.switcher.active(&g_compositor.switcher))
                        g_compositor.switcher.commit(&g_compositor.switcher);
                }
                swallow = 1;
                continue;
            }
            if (kc == INPUT_KEY_L && kv == INPUT_KEY_PRESS &&
                g_kbd_ctrl && g_kbd_alt)
            {
                g_compositor.login.lock_screen(&g_compositor.login);
                swallow = 1;
                continue;
            }
            if (kc == INPUT_KEY_TAB && (g_kbd_alt || g_compositor.switcher.active(&g_compositor.switcher)))
            {
                if (kv == INPUT_KEY_PRESS)
                {
                    if (!g_compositor.switcher.active(&g_compositor.switcher))
                    {
                        if (menu_is_open())
                            menu_close();
                        if (g_compositor.startmenu.active(&g_compositor.startmenu))
                        {
                            g_compositor.startmenu.close(&g_compositor.startmenu);
                            ime_cancel_composition();
                            g_compositor.taskbar.repaint(&g_compositor.taskbar);
                        }
                        if (g_compositor.desktop.rename_active(&g_compositor.desktop))
                        {
                            (void)g_compositor.desktop.rename_commit(&g_compositor.desktop);
                            ime_cancel_composition();
                            repaint_desktop_icons();
                        }
                        g_compositor.switcher.open(&g_compositor.switcher, g_kbd_shift);
                    }
                    else
                    {
                        g_compositor.switcher.cycle(&g_compositor.switcher, g_kbd_shift);
                    }
                }
                swallow = 1;
                continue;
            }
            if (g_compositor.switcher.active(&g_compositor.switcher))
            {
                if (kc == INPUT_KEY_ESC && kv == INPUT_KEY_PRESS)
                    g_compositor.switcher.cancel(&g_compositor.switcher);
                if (kc != INPUT_KEY_LEFTSHIFT &&
                    kc != INPUT_KEY_RIGHTSHIFT)
                    swallow = 1;
                continue;
            }
            /* Ctrl+Space：切换中英文输入法模式 */
            if (kc == INPUT_KEY_SPACE && g_kbd_ctrl)
            {
                if (kv == INPUT_KEY_PRESS)
                {
                    ime_toggle();
                    g_compositor.taskbar.repaint(&g_compositor.taskbar);
                    g_menu_captured_key = kc;
                }
                else if (kc == g_menu_captured_key)
                {
                    g_menu_captured_key = 0;
                }
                swallow = 1;
                continue;
            }
        }
        if (kevs[i].type == INPUT_EV_KEY && !menu_is_open() &&
            (g_compositor.startmenu.active(&g_compositor.startmenu) || g_compositor.desktop.rename_active(&g_compositor.desktop) ||
             g_compositor.desktop.focused_window != NULL))
        {
            uint16_t ikc = kevs[i].code;
            int ikv = kevs[i].value;

            if (ime_on_key(ikc, ikv))
            {
                if (ikv == INPUT_KEY_PRESS)
                    g_menu_captured_key = ikc;
                else if (ikc == g_menu_captured_key)
                    g_menu_captured_key = 0;
                swallow = 1;
                continue;
            }
        }
        if (kevs[i].type == INPUT_EV_KEY && calendar_active())
        {
            if (kevs[i].value == INPUT_KEY_PRESS)
                g_menu_captured_key = kevs[i].code;
            else if (kevs[i].code == g_menu_captured_key)
                g_menu_captured_key = 0;
            (void)calendar_on_key(kevs[i].code, kevs[i].value);
            if (!calendar_active())
                ime_cancel_composition();
            g_compositor.taskbar.repaint(&g_compositor.taskbar);
            swallow = 1;
            continue;
        }
        if (kevs[i].type == INPUT_EV_KEY && g_compositor.startmenu.active(&g_compositor.startmenu))
        {
            if (kevs[i].value == INPUT_KEY_PRESS)
                g_menu_captured_key = kevs[i].code;
            else if (kevs[i].code == g_menu_captured_key)
                g_menu_captured_key = 0;
            (void)g_compositor.startmenu.on_key(&g_compositor.startmenu, kevs[i].code, kevs[i].value);
            if (!g_compositor.startmenu.active(&g_compositor.startmenu))
                ime_cancel_composition();
            g_compositor.taskbar.repaint(&g_compositor.taskbar);
            swallow = 1;
            continue;
        }
        if (kevs[i].type == INPUT_EV_KEY && g_compositor.desktop.rename_active(&g_compositor.desktop))
        {
            if (kevs[i].value == INPUT_KEY_PRESS)
                g_menu_captured_key = kevs[i].code;
            else if (kevs[i].code == g_menu_captured_key)
                g_menu_captured_key = 0;
            if (g_compositor.desktop.rename_key(&g_compositor.desktop, kevs[i].code, kevs[i].value))
                repaint_desktop_icons();
            if (!g_compositor.desktop.rename_active(&g_compositor.desktop))
                ime_cancel_composition();
            swallow = 1;
            continue;
        }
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
        cs_window_t *fw = g_compositor.desktop.focused_window;

        if (fw != NULL && forward_events(fw, kevs, nev) != 0)
        {
            win_teardown(fw, "evt write");
            g_compositor.desktop.refocus_top(&g_compositor.desktop);
            layout_changed();
            return 1;
        }
    }
    return 1;
}
