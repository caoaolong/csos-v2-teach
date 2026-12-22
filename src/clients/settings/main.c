#include "settings.h"
#include <stdio.h>
#include <errno.h>
#include <string.h>
#include <unistd.h>


static bool g_frame_inflight;
static bool g_expose_pending;
static bool g_drag_redraw_pending;
static uint32_t g_focused;
static int g_ax;
static int g_ay;
static uint64_t g_last_click_ms;
static bool g_drag; /* 分隔条拖动中 */
static uint64_t g_drag_ms; /* 上次拖动位移的事件时间（看门狗用） */
static int g_cursor_shape = -1;

/* 客户区光标形状：分隔条=横向缩放，可点行/按钮=手型，
 * 输入框=I 型，其余普通箭头（默认）。 */
static void sync_cursor(void)
{
    int shape = COMP_CURSOR_ARROW;
    int ux = g_ax - (int)g_wx;
    int uy = g_ay - (int)g_wy;

    if (ux >= 0 && uy >= 0 && ux < (int)g_ww && uy < (int)g_wh)
    {
        if (ui_div_hit((uint32_t)ux, (uint32_t)uy))
            shape = COMP_CURSOR_EW;
        else if (ui_sidebar_hit((uint32_t)ux, (uint32_t)uy) >= 0)
            shape = COMP_CURSOR_HAND;
        else if (g_section == 0)
        {
            if (ui_apply_at(ux, uy) || ui_row_at(uy) >= 1)
                shape = COMP_CURSOR_HAND;
        }
        else if (g_section == 1)
        {
            if (ui_save_at(ux, uy))
                shape = COMP_CURSOR_HAND;
            else if (ui_net_row_at(uy) == 0 || ui_net_row_at(uy) == 1)
                shape = COMP_CURSOR_HAND;
            else if (ui_net_input_at(ux, uy) >= 0)
                shape = COMP_CURSOR_IBEAM;
        }
        else if (g_section == 2)
        {
            if (ui_lang_at(uy) >= 0)
                shape = COMP_CURSOR_HAND;
        }
        else if (g_section == 3)
        {
            if (ui_save_at(ux, uy))
                shape = COMP_CURSOR_HAND;
            else if (ui_tz_input_at(ux, uy))
                shape = COMP_CURSOR_IBEAM;
        }
    }
    if (shape == g_cursor_shape)
        return;
    g_cursor_shape = shape;
    comp_set_cursor(g_cmdfd, shape);
}

static int click_at(int cx, int cy)
{
    uint32_t ux = (uint32_t)(cx < 0 ? 0 : cx);
    uint32_t uy = (uint32_t)(cy < 0 ? 0 : cy);
    int dirty = 0;

    if (ux >= g_ww || uy >= g_wh)
        return 0;
    if (ui_div_hit(ux, uy))
    {
        g_drag = 1;
        g_drag_ms = 0; /* 按下即清零：首次位移免看门狗判定 */
        return 0;
    }
    g_drag = 0;
    {
        long sec = ui_sidebar_hit(ux, uy);

        if (sec >= 0)
        {
            if (sec < (long)SET_NSECTIONS && sec != g_section)
            {
                g_section = sec;
                dirty = 1;
                g_status[0] = '\0';
            }
            goto done;
        }
    }
    if (g_section == 0)
    {
        if (ui_apply_at((int)ux, (int)uy))
        {
            if (ui_do_apply() == 0)
                dirty = 1;
        }
        else
        {
            long row = ui_row_at((int)uy);

            if (row >= 1 && row <= (long)SET_NMODES)
            {
                g_sel = row - 1;
                dirty = 1;
                g_status[0] = '\0';
            }
        }
    }
    else if (g_section == 1)
    {
        /* 网络页：点单选行即选中该模式；点输入行聚焦；点 Save 保存 */
        if (ui_save_at((int)ux, (int)uy))
        {
            g_net_focus = 7;
            if (ui_net_do_save() == 0)
                dirty = 1;
        }
        else
        {
            long fr = ui_net_row_at((int)uy);

            if (fr == 0 || fr == 1)
            {
                g_net_focus = fr;
                g_net_dhcp = (fr == 0) ? 1 : 0;
                dirty = 1;
                g_status[0] = '\0';
            }
            else if (fr >= 2 && fr <= 7)
            {
                g_net_focus = fr;
                dirty = 1;
                g_status[0] = '\0';
            }
        }
    }
    else if (g_section == 2)
    {
        /* 语言页：点单选行立即切换并写入 /etc/system.cfg */
        long lr = ui_lang_at((int)uy);

        if (lr >= 0)
        {
            if (ui_lang_select((int)lr))
                dirty = 1;
        }
    }
    else
    {
        /* 时间页：点击 Save 保存时区 */
        if (g_section == 3 && ui_save_at((int)ux, (int)uy))
        {
            ui_tz_do_save();
            dirty = 1;
        }
    }
done:
    if (dirty)
    {
        if (full_redraw() != 0)
            return -1;
        g_frame_inflight = 1;
    }
    return 0;
}

static int on_key_press(uint16_t code)
{
    int dirty = 0;

    if (code == INPUT_KEY_TAB)
    {
        /* Tab 在 Display/Network/Language 分区之间切换（键盘可达性） */
        g_section = (g_section + 1) % SET_NSECTIONS;
        g_status[0] = '\0';
        if (full_redraw() != 0)
            return -1;
        g_frame_inflight = 1;
        return 0;
    }
    if (g_section == 2)
    {
        if (code == INPUT_KEY_UP || code == INPUT_KEY_LEFT ||
            code == INPUT_KEY_DOWN || code == INPUT_KEY_RIGHT)
        {
            int want = (code == INPUT_KEY_UP || code == INPUT_KEY_LEFT) ? 0
                                                                        : 1;

            if (ui_lang_select(want))
                dirty = 1;
        }
        else if (code == INPUT_KEY_ENTER || code == INPUT_KEY_SPACE)
        {
            return 0;
        }
        else
        {
            return 0;
        }
        if (dirty)
        {
            if (full_redraw() != 0)
                return -1;
            g_frame_inflight = 1;
        }
        return 0;
    }
    if (g_section == 3)
    {
        if (code == INPUT_KEY_ENTER)
        {
            if (ui_tz_do_save() == 0)
                dirty = 1;
        }
        else if (ui_tz_type(code))
        {
            dirty = 1;
        }
        else
        {
            return 0;
        }
        if (dirty)
        {
            if (full_redraw() != 0)
                return -1;
            g_frame_inflight = 1;
        }
        return 0;
    }
    if (g_section == 1)
    {
        /* 网络页：Up/Down 换行；Left/Right 在输入框内移动光标；
           Enter 在单选行选中、在输入行跳下一行、在 Save 行保存；
           其它可打印键填入当前输入框 */
        if (code == INPUT_KEY_UP)
        {
            g_net_focus = g_net_focus > 0 ? g_net_focus - 1 : 7;
            dirty = 1;
        }
        else if (code == INPUT_KEY_DOWN)
        {
            g_net_focus = g_net_focus < 7 ? g_net_focus + 1 : 0;
            dirty = 1;
        }
        else if (code == INPUT_KEY_LEFT || code == INPUT_KEY_RIGHT)
        {
            if (g_net_focus == 0 || g_net_focus == 1)
            {
                g_net_dhcp = g_net_focus == 0 ? 1 : 0;
                dirty = 1;
            }
            else if (ui_net_type(code) != 0)
            {
                dirty = 1;
            }
        }
        else if (code == INPUT_KEY_ENTER)
        {
            if (g_net_focus == 0 || g_net_focus == 1)
            {
                g_net_dhcp = g_net_focus == 0 ? 1 : 0;
                dirty = 1;
            }
            else if (g_net_focus >= 2 && g_net_focus <= 6)
            {
                g_net_focus++;
                dirty = 1;
            }
            else if (ui_net_do_save() == 0)
            {
                dirty = 1;
            }
        }
        else if (ui_net_type(code) != 0)
        {
            dirty = 1;
        }
        else
        {
            return 0;
        }
        if (dirty)
        {
            if (full_redraw() != 0)
                return -1;
            g_frame_inflight = 1;
        }
        return 0;
    }

    switch (code)
    {
    case INPUT_KEY_UP:
        g_sel = g_sel > 0 ? g_sel - 1 : 0;
        dirty = 1;
        break;
    case INPUT_KEY_DOWN:
        g_sel = g_sel < (long)SET_NMODES - 1 ? g_sel + 1
                                              : (long)SET_NMODES - 1;
        dirty = 1;
        break;
    case INPUT_KEY_ENTER:
        if (ui_do_apply() == 0)
            dirty = 1;
        break;
    default:
        return 0;
    }
    if (dirty)
    {
        unsigned long i = 0;

        if (code != INPUT_KEY_ENTER)
            g_status[i] = '\0';
        if (full_redraw() != 0)
            return -1;
        g_frame_inflight = 1;
    }
    return 0;
}

int main()
{
    if (settings_handshake() != 0)
    {
        exit(1);
    }
    ui_net_load();
    ui_lang_load();
    ui_tz_load();
    if (full_redraw() != 0)
        exit(1);
    g_frame_inflight = 1;
    for (;;)
    {
        int fr;
        comp_hdr_t *h = &g_evth;
        uint8_t *payload = g_evt_payload;

        for (;;)
        {
            errno = 0;
            fr = comp_reader_feed(&g_evtr, g_evtfd, h, payload,
                                  sizeof(g_evt_payload));
            if (fr == 0)
                break;
            if (fr < 0)
                goto reconnect;
            if (h->type == COMP_MSG_FOCUS)
            {
                if (h->len >= 4)
                    g_focused = payload[0] | ((uint32_t)payload[1] << 8) |
                                ((uint32_t)payload[2] << 16) |
                                ((uint32_t)payload[3] << 24);
                continue;
            }
            if (h->type == COMP_MSG_LOCALE)
            {
                if (h->len >= 1 && payload[0] <= 1 &&
                    (int)payload[0] != g_lang)
                {
                    ui_lang_set_remote(payload[0]);
                    if (g_frame_inflight)
                        g_expose_pending = 1;
                    else
                    {
                        if (full_redraw() != 0)
                            goto reconnect;
                        g_frame_inflight = 1;
                    }
                }
                continue;
            }
            if (h->type == COMP_MSG_EXPOSE)
            {
                if (g_frame_inflight)
                {
                    g_expose_pending = 1;
                }
                else
                {
                    if (full_redraw() != 0)
                        goto reconnect;
                    g_frame_inflight = 1;
                }
                continue;
            }
            if (h->type == COMP_MSG_WIN_GEOM)
            {
                if (h->len == sizeof(comp_win_t))
                {
                    comp_win_t *nw = (comp_win_t *)payload;
                    uint32_t sc = nw->scale < 1 ? 1 : nw->scale;
                    uint32_t ocols = g_cols;
                    uint32_t orows = g_rows;
                    uint32_t oww = g_ww;
                    uint32_t owh = g_wh;

                    if (sc > 4)
                        sc = 4;
                    g_wx = nw->x;
                    g_wy = nw->y;
                    g_ww = nw->w;
                    g_wh = nw->h;
                    g_cw = COMP_FONT_W * sc;
                    g_ch = COMP_FONT_H * sc;
                    g_cols = nw->w / g_cw;
                    g_rows = nw->h / g_ch;
                    if (g_cols > 256)
                        g_cols = 256;
                    if (g_rows > 96)
                        g_rows = 96;
                    if (g_cols == 0 || g_rows < 1)
                        goto reconnect;
                    /* 纯移动窗口只更新坐标，不整窗重绘，避免拖动闪烁 */
                    if (g_cols != ocols || g_rows != orows ||
                        g_ww != oww || g_wh != owh)
                    {
                        if (full_redraw() != 0)
                            goto reconnect;
                        g_frame_inflight = 1;
                    }
                }
                sync_cursor();
                continue;
            }
            if (h->type == COMP_MSG_CURSOR)
            {
                if (h->len >= 8)
                {
                    g_ax = (int)((uint32_t)payload[0] |
                                 ((uint32_t)payload[1] << 8) |
                                 ((uint32_t)payload[2] << 16) |
                                 ((uint32_t)payload[3] << 24));
                    g_ay = (int)((uint32_t)payload[4] |
                                 ((uint32_t)payload[5] << 8) |
                                 ((uint32_t)payload[6] << 16) |
                                 ((uint32_t)payload[7] << 24));
                    sync_cursor();
                }
                continue;
            }
            if (h->type == COMP_MSG_CLOSE)
            {
                comp_send(g_cmdfd, COMP_MSG_DESTROY, NULL, 0);
                exit(0);
            }
            if (h->type == COMP_MSG_FRAME_DONE)
            {
                g_frame_inflight = 0;
                if (g_expose_pending || g_drag_redraw_pending)
                {
                    g_expose_pending = 0;
                    g_drag_redraw_pending = 0;
                    if (full_redraw() != 0)
                        goto reconnect;
                    g_frame_inflight = 1;
                }
                continue;
            }
            if (h->type != COMP_MSG_EVTS)
                continue;
            {
                long nev = (long)(h->len / sizeof(input_event_t));
                input_event_t *evs = (input_event_t *)payload;
                long k;
                int drag_dirty = 0;

                for (k = 0; k < nev; k++)
                {
                    /* 看门狗：按下后 3s 无位移则释放拖动（防 release 包丢失导致粘滞）；
                       g_drag_ms==0 表示按下后尚无位移，不判定 */
                    if (g_drag && g_drag_ms != 0 &&
                        evs[k].time_ms > g_drag_ms + 3000)
                        g_drag = 0;
                    if (evs[k].type == INPUT_EV_REL)
                    {
                        if (evs[k].code == INPUT_REL_X)
                            g_ax += evs[k].value;
                        else if (evs[k].code == INPUT_REL_Y)
                            g_ay += evs[k].value;
                        if (g_drag)
                        {
                            long cx = (long)g_ax - (long)g_wx;

                            g_drag_ms = evs[k].time_ms;
                            if (cx < 0)
                                cx = 0;
                            if (ui_drag_to((uint32_t)cx) != 0)
                                drag_dirty = 1;
                        }
                    }
                    else if (evs[k].type == INPUT_EV_KEY)
                    {
                        if (evs[k].code == INPUT_BTN_LEFT)
                        {
                            if (evs[k].value == INPUT_KEY_PRESS)
                            {
                                if (click_at(g_ax - (int)g_wx,
                                             g_ay - (int)g_wy) != 0)
                                    goto reconnect;
                            }
                            else if (g_drag)
                            {
                                g_drag = 0;
                            }
                        }
                        else if (evs[k].value == INPUT_KEY_PRESS)
                        {
                            if (on_key_press(evs[k].code) != 0)
                                goto reconnect;
                        }
                    }
                    else if (evs[k].type == INPUT_EV_TEXT)
                    {
                        int handled = 0;

                        if (g_section == 3)
                            handled = ui_tz_text_cp((uint32_t)evs[k].value);
                        else if (g_section == 1)
                            handled = ui_net_text_cp((uint32_t)evs[k].value);
                        if (handled != 0)
                        {
                            if (full_redraw() != 0)
                                goto reconnect;
                            g_frame_inflight = 1;
                        }
                    }
                }
                if (drag_dirty)
                {
                    if (g_frame_inflight)
                        g_drag_redraw_pending = 1;
                    else
                    {
                        if (full_redraw() != 0)
                            goto reconnect;
                        g_frame_inflight = 1;
                    }
                }
                sync_cursor();
            }
        }
        comp_wait_socket(g_evtfd, -1);
        continue;
    reconnect:
        g_frame_inflight = 0;
        g_expose_pending = 0;
        g_drag_redraw_pending = 0;
        if (settings_handshake() != 0)
        {
            exit(1);
        }
        if (full_redraw() != 0)
            exit(1);
        g_frame_inflight = 1;
    }
    return 0;
}
