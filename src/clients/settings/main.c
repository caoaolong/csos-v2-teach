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
                continue; /* 空窗口：光标位置暂无用 */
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
            /* 输入事件：空窗口暂不消费，只排空 */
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
