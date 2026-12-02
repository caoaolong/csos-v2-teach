#include "settings.h"
#include <stdio.h>
#include <errno.h>
#include <string.h>
#include <unistd.h>

/* settings：空设置窗口主循环（内容后续迭代）。
 * 合成背压照 fm 模式：整窗重画后置 in_flight，直到 FRAME_DONE 清零。 */

static int g_frame_inflight;
static int g_expose_pending;
static uint32_t g_focused;
static int g_ax; /* 跟踪的光标屏坐标（CURSOR 校准 + REL 累加） */
static int g_ay;
static uint64_t g_last_click_ms;

/* 点击路由：应用钮 → 应用；候选行 → 选中。返回 0 正常，-1 需重连 */
static int click_at(int cx, int cy)
{
    uint32_t ux = (uint32_t)(cx < 0 ? 0 : cx);
    uint32_t uy = (uint32_t)(cy < 0 ? 0 : cy);
    int dirty = 0;

    if (ux >= g_ww || uy >= g_wh)
        return 0;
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
            g_status[0] = '\0'; /* 切候选清掉旧状态 */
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

static int on_key_press(uint16_t code)
{
    int dirty = 0;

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
    printf("settings: connecting compositor\n");
    if (settings_handshake() != 0)
    {
        printf("settings: handshake failed\n");
        exit(1);
    }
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
                    if (g_cols == 0 || g_rows < 1)
                        goto reconnect;
                    if (full_redraw() != 0)
                        goto reconnect;
                    g_frame_inflight = 1;
                }
                continue;
            }
            if (h->type == COMP_MSG_CURSOR)
            {
                /* 服务端绝对光标（屏坐标）：REL 累加的校准基点 */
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
                                if (click_at(g_ax - (int)g_wx,
                                             g_ay - (int)g_wy) != 0)
                                    goto reconnect;
                            }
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
        printf("settings: compositor lost, reconnecting\n");
        g_frame_inflight = 0;
        g_expose_pending = 0;
        if (settings_handshake() != 0)
        {
            printf("settings: re-handshake failed\n");
            exit(1);
        }
        if (full_redraw() != 0)
            exit(1);
        g_frame_inflight = 1;
    }
    return 0;
}
