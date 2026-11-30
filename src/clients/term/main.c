#include "term.h"
#include <stdio.h>
#include <errno.h>
#include <string.h>
#include <unistd.h>

/* term：compositor 的第一个正式客户端（终端） */

int main()
{
    printf("term: connecting compositor\n");
    if (term_handshake() != 0)
    {
        printf("term: handshake failed\n");
        exit(1);
    }
    term_reset();
    if (full_redraw() != 0)
        exit(1);
    if (term_puts("csos term v2 -- minimal shell\n") != 0)
        exit(1);
    if (shell_prompt() != 0)
        exit(1);
    for (;;)
    {
        int key_active = 0; /* 本轮是否有按键活动（键盘/鼠标键）：
                             * 纯鼠标移动与光标同步不算，不复位闪烁 */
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
                goto reconnect; /* compositor 挂了，重连 */
            if (h->type == COMP_MSG_FOCUS)
            {
                /* 单窗口恒聚焦；记下状态备用 */
                if (h->len >= 4)
                    g_focused = payload[0] | ((uint32_t)payload[1] << 8) |
                                ((uint32_t)payload[2] << 16) | ((uint32_t)payload[3] << 24);
                key_active = 1; /* 焦点变化：光标立刻可见 */
                continue;
            }
            if (h->type == COMP_MSG_EXPOSE)
            {
                if (full_redraw() != 0)
                    goto reconnect;
                key_active = 1; /* 重画后：光标立刻可见 */
                continue;
            }
            if (h->type == COMP_MSG_WIN_GEOM)
            {
                /* 窗口被移动/改变：重读几何并全量重画 */
                if (h->len == sizeof(comp_win_t))
                {
                    comp_win_t *nw = (comp_win_t *)payload;
                    uint32_t sc = nw->scale < 1 ? 1 : nw->scale;
                    uint32_t ocols = g_cols;
                    uint32_t orows = g_rows;

                    if (sc > 4)
                        sc = 4;
                    g_cw = COMP_FONT_W * sc;
                    g_ch = COMP_FONT_H * sc;
                    g_cols = nw->w / g_cw;
                    g_rows = nw->h / g_ch;
                    if (g_cols > TERM_MAX_COLS)
                        g_cols = TERM_MAX_COLS;
                    if (g_rows > TERM_MAX_ROWS)
                        g_rows = TERM_MAX_ROWS;
                    if (g_cols == 0 || g_rows < 2)
                        goto reconnect;
                    /* 左上锚定：网格从 (0,0) 起排，多余像素只留右/下 */
                    g_ox = 0;
                    g_oy = 0;
                    if (g_cx >= g_cols)
                        g_cx = g_cols - 1;
                    if (g_cy >= g_rows)
                        g_cy = g_rows - 2;
                    if (g_cols != ocols || g_rows != orows)
                    {
                        /* 网格尺寸变了：半截输入行作废，重画后给新提示 */
                        g_line_len = 0;
                        if (full_redraw() != 0)
                            goto reconnect;
                        if (shell_prompt() != 0)
                            goto reconnect;
                    }
                    else if (full_redraw() != 0)
                        goto reconnect;
                }
                key_active = 1; /* 几何变化重画后：光标立刻可见 */
                continue;
            }
            if (h->type == COMP_MSG_CURSOR)
            {
                /* 服务端绝对光标（屏坐标，已钳制）：直接同步 */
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
                    if (draw_status() != 0)
                        goto reconnect;
                }
                continue;
            }
            if (h->type == COMP_MSG_CLOSE)
            {
                /* 服务端请求关闭：回 DESTROY 后正常退出（init 见 0 不重启） */
                comp_send(g_cmdfd, COMP_MSG_DESTROY, NULL, 0);
                exit(0);
            }
            if (h->type != COMP_MSG_EVTS)
                continue;
            {
                long nev = (long)(h->len / sizeof(input_event_t));
                input_event_t *evs = (input_event_t *)payload;
                long k;

                /* 只有按键类事件（键盘/鼠标键）算活动：纯 REL 移动不复位闪烁 */
                for (k = 0; k < nev; k++)
                {
                    if (evs[k].type == INPUT_EV_KEY)
                    {
                        key_active = 1;
                        break;
                    }
                }
                if (shell_on_evts(evs, nev) != 0)
                    goto reconnect;
            }
        }
        if (screen_tick(key_active) != 0)
            goto reconnect;
        if (!key_active)
            sleep(5); /* 无按键：~200Hz 轮询，闪烁节拍与空闲时一致 */
        continue;
    reconnect:
        printf("term: compositor lost, reconnecting\n");
        if (term_handshake() != 0)
        {
            printf("term: re-handshake failed\n");
            exit(1);
        }
        term_reset();
        if (full_redraw() != 0)
            exit(1);
        if (term_puts("csos term v2 -- reconnected\n") != 0)
            exit(1);
        if (shell_prompt() != 0)
            exit(1);
    }
    return 0;
}
