#include "fm.h"
#include <stdio.h>
#include <errno.h>
#include <string.h>
#include <unistd.h>

/* fm：文件管理器（“此电脑” -> 分区 -> 目录树浏览）。
 * 合成背压照 term 模式：整窗重画发出后置 in_flight，直到 FRAME_DONE 清零。 */

static int g_frame_inflight;
static int g_expose_pending;

int g_ax;
int g_ay;
uint32_t g_mbuttons;
uint32_t g_focused;
uint64_t g_last_click_ms;
long g_last_click_row = -1;

#define FM_DBL_MS 500

/* 客户区点击路由：工具栏（按钮/面包屑）→ 侧栏 → 内容列表。
 * 返回 -1 需重连，0 正常。 */
static int click_at(int cx, int cy, uint64_t now_ms)
{
    uint32_t ux = (uint32_t)cx;
    uint32_t uy = (uint32_t)cy;
    int dirty = 0;

    if (ux >= g_ww || uy >= g_wh)
        return 0;
    /* 工具栏 */
    if (uy < g_ch)
    {
        if (uy >= 2 && uy < g_ch - 2)
        {
            if (ux >= g_btn_back_x0 && ux < g_btn_back_x0 + g_btn_w)
            {
                if (!g_is_root)
                {
                    fm_back();
                    dirty = 1;
                }
            }
            else if (ux >= g_btn_root_x0 && ux < g_btn_root_x0 + g_btn_w)
            {
                if (!g_is_root)
                {
                    fm_to_root();
                    dirty = 1;
                }
            }
            else
            {
                int i;

                for (i = 1; i < g_nsegs; i++)
                {
                    if (ux >= g_seg_x0[i] && ux < g_seg_x1[i])
                    {
                        if (fm_goto_prefix(g_seg_len[i]) == 0)
                            dirty = 1;
                        break;
                    }
                }
            }
        }
        if (dirty)
        {
            if (full_redraw() != 0)
                return -1;
            g_frame_inflight = 1;
        }
        return 0;
    }
    /* 状态栏 */
    if (uy >= (g_rows - 1) * g_ch)
        return 0;
    /* 侧栏：单击即跳转（Explorer 行为） */
    if (g_side_w != 0 && ux < g_side_w)
    {
        long row = (long)(uy / g_ch) - 1;

        if (row >= 0 && row < g_side_rows)
        {
            if (row == 0)
            {
                if (!g_is_root)
                {
                    fm_to_root();
                    dirty = 1;
                }
            }
            else if (fm_enter_mount(row - 1) == 0)
                dirty = 1;
        }
        if (dirty)
        {
            if (full_redraw() != 0)
                return -1;
            g_frame_inflight = 1;
        }
        return 0;
    }
    /* 内容列表：单击选中，双击打开 */
    {
        long x0 = g_side_w != 0 ? (long)g_side_w : 0;
        long row = (long)(uy / g_ch) - 2; /* 工具栏 + 列头 */

        if (row < 0)
            return 0;
        row += g_top;
        if (row < 0 || row >= fm_row_count())
            return 0;
        if (row == g_sel && g_last_click_row == row &&
            now_ms - g_last_click_ms < FM_DBL_MS)
        {
            fm_open_sel();
            g_last_click_row = -1;
            if (full_redraw() != 0)
                return -1;
            g_frame_inflight = 1;
            return 0;
        }
        g_sel = row;
        fm_clamp_view();
        g_last_click_ms = now_ms;
        g_last_click_row = row;
        if (full_redraw() != 0)
            return -1;
        g_frame_inflight = 1;
    }
    return 0;
}

static int on_key_press(uint16_t code)
{
    int dirty = 0;

    switch (code)
    {
    case INPUT_KEY_UP:
        fm_move_sel(-1);
        dirty = 1;
        break;
    case INPUT_KEY_DOWN:
        fm_move_sel(1);
        dirty = 1;
        break;
    case INPUT_KEY_ENTER:
        fm_open_sel();
        dirty = 1;
        break;
    case INPUT_KEY_BACKSPACE:
        fm_back();
        dirty = 1;
        break;
    default:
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

int main()
{
    printf("fm: connecting compositor\n");
    if (fm_handshake() != 0)
    {
        printf("fm: handshake failed\n");
        exit(1);
    }
    fm_to_root();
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
                goto reconnect; /* compositor 挂了，重连 */
            if (h->type == COMP_MSG_FOCUS)
            {
                if (h->len >= 4)
                    g_focused = payload[0] | ((uint32_t)payload[1] << 8) |
                                ((uint32_t)payload[2] << 16) |
                                ((uint32_t)payload[3] << 24);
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
                    if (g_cols == 0 || g_rows < 3)
                        goto reconnect;
                    fm_clamp_view();
                    if (full_redraw() != 0)
                        goto reconnect;
                    g_frame_inflight = 1;
                }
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
                if (g_expose_pending)
                {
                    g_expose_pending = 0;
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

                for (k = 0; k < nev; k++)
                {
                    if (evs[k].type == INPUT_EV_REL)
                    {
                        /* 自跟踪光标：CURSOR 校准 + REL 累加，命中才精确 */
                        if (evs[k].code == INPUT_REL_X)
                            g_ax += evs[k].value;
                        else if (evs[k].code == INPUT_REL_Y)
                            g_ay += evs[k].value;
                    }
                    else if (evs[k].type == INPUT_EV_KEY)
                    {
                        if (evs[k].code == INPUT_BTN_LEFT)
                        {
                            if (evs[k].value == INPUT_KEY_PRESS)
                            {
                                int r = click_at(g_ax - (int)g_wx,
                                                 g_ay - (int)g_wy,
                                                 evs[k].time_ms);

                                if (r != 0)
                                    goto reconnect;
                            }
                            g_mbuttons =
                                evs[k].value
                                    ? g_mbuttons | 0x01u
                                    : g_mbuttons & (uint32_t)~0x01u;
                        }
                        else if (evs[k].value == INPUT_KEY_PRESS)
                        {
                            if (on_key_press(evs[k].code) != 0)
                                goto reconnect;
                        }
                    }
                }
            }
        }
        sleep(5);
        continue;
    reconnect:
        printf("fm: compositor lost, reconnecting\n");
        g_frame_inflight = 0;
        g_expose_pending = 0;
        if (fm_handshake() != 0)
        {
            printf("fm: re-handshake failed\n");
            exit(1);
        }
        fm_to_root();
        if (full_redraw() != 0)
            exit(1);
        g_frame_inflight = 1;
    }
    return 0;
}
