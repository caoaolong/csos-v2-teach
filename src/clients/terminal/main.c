#include "terminal.h"
#include <stdio.h>
#include <errno.h>
#include <signal.h>
#include <string.h>
#include <unistd.h>


static bool g_frame_inflight;
static bool g_expose_pending;
static int g_cursor_shape = -1;

/* 终端客户区整片是文本网格：指针在窗口内即 I 型光标 */
static void sync_cursor(void)
{
    int shape = COMP_CURSOR_ARROW;

    if (g_mx >= (int)g_wx && g_my >= (int)g_wy &&
        g_mx < (int)(g_wx + g_ww) && g_my < (int)(g_wy + g_wh))
        shape = COMP_CURSOR_IBEAM;
    if (shape == g_cursor_shape)
        return;
    g_cursor_shape = shape;
    comp_set_cursor(g_cmdfd, shape);
}

int main()
{
    (void)signal(SIGPIPE, SIG_IGN);
    if (terminal_handshake() != 0)
    {
        exit(1);
    }
    terminal_reset();
    if (full_redraw() != 0)
        exit(1);
    if (shell_prompt() != 0)
        exit(1);
    for (;;)
    {
        int key_active = 0;
        int fr;
        comp_hdr_t *h = &g_evth;
        uint8_t *payload = g_evt_payload;

        for (;;)
        {
            errno = 0;
            fr = comp_reader_feed(&g_evtr, g_evtfd, h, payload, sizeof(g_evt_payload));
            if (fr == 0)
                break;
            if (fr < 0)
                goto reconnect;
            if (h->type == COMP_MSG_FOCUS)
            {
                if (h->len >= 4)
                    g_focused = payload[0] | ((uint32_t)payload[1] << 8) |
                                ((uint32_t)payload[2] << 16) | ((uint32_t)payload[3] << 24);
                key_active = 1;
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
                key_active = 1;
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
                    g_cw = COMP_FONT_W * sc;
                    g_ch = COMP_FONT_H * sc;
                    /* 客户区几何必须跟着 GEOM 一起更新：full_redraw 用
                       g_ww/g_wh 铺整窗背景，漏更新会让放大后的窗口只在
                       旧尺寸范围内清屏，右侧/下方留下未初始化的窗口缓冲区 */
                    g_wx = nw->x;
                    g_wy = nw->y;
                    g_ww = nw->w;
                    g_wh = nw->h;
                    {
                        uint32_t sbw = terminal_sbw();
                        uint32_t text_w = nw->w > sbw ? nw->w - sbw : 0;

                        g_cols = text_w / g_cw;
                    }
                    g_rows = nw->h / g_ch;
                    if (g_cols > TERMINAL_MAX_COLS)
                        g_cols = TERMINAL_MAX_COLS;
                    if (g_rows > TERMINAL_MAX_ROWS)
                        g_rows = TERMINAL_MAX_ROWS;
                    if (g_cols == 0 || g_rows < 2)
                        goto reconnect;
                    g_ox = 0;
                    g_oy = 0;
                    if (g_cx >= g_cols)
                        g_cx = g_cols - 1;
                    if (g_cy >= g_rows)
                        g_cy = g_rows - 2;
                    if (g_cols != ocols || g_rows != orows ||
                        g_ww != oww || g_wh != owh)
                    {
                        if (full_redraw() != 0)
                            goto reconnect;
                        g_frame_inflight = 1;
                        if (shell_reanchor() != 0)
                            goto reconnect;
                    }
                }
                key_active = 1;
                continue;
            }
            if (h->type == COMP_MSG_CURSOR)
            {
                if (h->len >= 8)
                {
                    g_mx = (int)((uint32_t)payload[0] |
                                 ((uint32_t)payload[1] << 8) |
                                 ((uint32_t)payload[2] << 16) |
                                 ((uint32_t)payload[3] << 24));
                    g_my = (int)((uint32_t)payload[4] |
                                 ((uint32_t)payload[5] << 8) |
                                 ((uint32_t)payload[6] << 16) |
                                 ((uint32_t)payload[7] << 24));
                    sync_cursor();
                    if (screen_pointer_move(g_mx, g_my) != 0)
                        goto reconnect;
                    if (draw_status() != 0)
                        goto reconnect;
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
                key_active = 1;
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
                    if (evs[k].type == INPUT_EV_KEY ||
                        evs[k].type == INPUT_EV_TEXT)
                    {
                        key_active = 1;
                        break;
                    }
                }
                if (shell_on_evts(evs, nev) != 0)
                    goto reconnect;
            }
        }
        {
            int tick = shell_child_tick();

            if (tick < 0)
                goto reconnect;
            if (tick > 0)
            {
                comp_send(g_cmdfd, COMP_MSG_DESTROY, NULL, 0);
                exit(0);
            }
        }
        if (screen_tick(key_active) != 0)
            goto reconnect;
        if (!key_active)
        {
            int cfd = shell_child_fd();

            if (cfd < 0)
            {
                comp_wait_socket(g_evtfd, 500);
            }
            else
            {
                struct pollfd pfds[2];

                pfds[0].fd = g_evtfd;
                pfds[0].events = POLLIN;
                pfds[0].revents = 0;
                pfds[1].fd = cfd;
                pfds[1].events = POLLIN;
                pfds[1].revents = 0;
                (void)poll(pfds, 2, 50);
            }
        }
        continue;
    reconnect:
        g_frame_inflight = 0;
        g_expose_pending = 0;
        if (terminal_handshake() != 0)
        {
            exit(1);
        }
        terminal_reset();
        if (full_redraw() != 0)
            exit(1);
        if (shell_prompt() != 0)
            exit(1);
    }
    return 0;
}
