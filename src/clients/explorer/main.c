#include "explorer.h"
#include <stdio.h>
#include <errno.h>
#include <string.h>
#include <unistd.h>


static bool g_frame_inflight;
static bool g_expose_pending;
static bool g_drag_redraw_pending;

int g_prompt_kind;
char g_prompt_buf[EXPLORER_PROMPT_MAX];
unsigned long g_prompt_len;
bool g_shift;

int g_ax;
int g_ay;
uint32_t g_mbuttons;
uint32_t g_focused;
uint64_t g_last_click_ms;
long g_last_click_row = -1;
static bool g_drag; /* 分隔条拖动中 */
static uint64_t g_drag_ms; /* 上次拖动位移的事件时间（看门狗用） */

#define EXPLORER_DBL_MS 500

static int g_cursor_shape = -1;

/* 客户区光标：分隔条=横向缩放；工具栏/侧栏可点项=手型；文件条目=普通箭头 */
static void sync_cursor(void)
{
    int shape = COMP_CURSOR_ARROW;
    int ux = g_ax - (int)g_wx;
    int uy = g_ay - (int)g_wy;

    if (ux >= 0 && uy >= 0 && ux < (int)g_ww && uy < (int)g_wh)
    {
        if (g_side_w != 0 && explorer_div_hit((uint32_t)ux, (uint32_t)uy))
            shape = COMP_CURSOR_EW;
        else if (uy < (int)g_ch)
        {
            if (uy >= 2 && uy < (int)g_ch - 2)
            {
                int i;

                if (!g_is_root &&
                    ux >= (int)g_btn_back_x0 &&
                    ux < (int)g_btn_back_x0 + (int)g_btn_w)
                    shape = COMP_CURSOR_HAND;
                else if (!g_is_root &&
                         ux >= (int)g_btn_root_x0 &&
                         ux < (int)g_btn_root_x0 + (int)g_btn_w)
                    shape = COMP_CURSOR_HAND;
                else
                {
                    for (i = 1; i < g_nsegs; i++)
                    {
                        if (ux >= (int)g_seg_x0[i] && ux < (int)g_seg_x1[i])
                        {
                            shape = COMP_CURSOR_HAND;
                            break;
                        }
                    }
                }
            }
        }
        else if (g_side_w != 0 && ux < (int)g_side_w &&
                 explorer_sidebar_hit((uint32_t)ux, (uint32_t)uy) >= 0)
            shape = COMP_CURSOR_HAND;
    }
    if (shape == g_cursor_shape)
        return;
    g_cursor_shape = shape;
    comp_set_cursor(g_cmdfd, shape);
}

static int click_at(int cx, int cy, uint64_t now_ms)
{
    uint32_t ux = (uint32_t)cx;
    uint32_t uy = (uint32_t)cy;
    int dirty = 0;

    if (g_prompt_kind != EXPLORER_PROMPT_NONE)
    {
        g_drag = 0;
        return 0;
    }
    if (ux >= g_ww || uy >= g_wh)
        return 0;
    if (g_side_w != 0 && explorer_div_hit(ux, uy) != 0)
    {
        g_drag = 1;
        g_drag_ms = 0; /* 按下即清零：首次位移免看门狗判定 */
        return 0;
    }
    g_drag = 0;
    if (uy < g_ch)
    {
        if (uy >= 2 && uy < g_ch - 2)
        {
            if (ux >= g_btn_back_x0 && ux < g_btn_back_x0 + g_btn_w)
            {
                if (!g_is_root)
                {
                    explorer_back();
                    dirty = 1;
                }
            }
            else if (ux >= g_btn_root_x0 && ux < g_btn_root_x0 + g_btn_w)
            {
                if (!g_is_root)
                {
                    explorer_to_root();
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
                        if (explorer_goto_prefix(g_seg_len[i]) == 0)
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
    if (uy >= (g_rows - 1) * g_ch)
        return 0;
    if (g_side_w != 0 && ux < g_side_w)
    {
        long sec = explorer_sidebar_hit(ux, uy);

        if (sec == 0)
        {
            if (!g_is_root)
            {
                explorer_to_root();
                dirty = 1;
            }
        }
        else if (sec > 0)
        {
            if (explorer_enter_mount(sec - 1) == 0)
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
    {
        long x0 = g_side_w != 0 ? (long)g_side_w : 0;
        long row = (long)(uy / g_ch) - 2;

        if (row < 0)
            return 0;
        row += g_top;
        if (row < 0 || row >= explorer_row_count())
            return 0;
        if (row == g_sel && g_last_click_row == row &&
            now_ms - g_last_click_ms < EXPLORER_DBL_MS)
        {
            explorer_open_sel();
            g_last_click_row = -1;
            if (full_redraw() != 0)
                return -1;
            g_frame_inflight = 1;
            return 0;
        }
        g_sel = row;
        explorer_clamp_view();
        g_last_click_ms = now_ms;
        g_last_click_row = row;
        if (full_redraw() != 0)
            return -1;
        g_frame_inflight = 1;
    }
    return 0;
}

static int join_path(const char *dir, const char *name, char *out, unsigned long cap)
{
    unsigned long dl = strlen(dir);
    unsigned long nl = strlen(name);
    unsigned long i;

    if (dl + 1 + nl + 1 > cap)
        return -1;
    for (i = 0; i < dl; i++)
        out[i] = dir[i];
    if (dl == 0 || out[dl - 1] != '/')
        out[dl++] = '/';
    for (i = 0; i <= nl; i++)
        out[dl + i] = name[i];
    return 0;
}

/* 操作后把选中行落到目标名字上，省得用户再翻一遍 */
static void select_by_name(const char *name)
{
    long i;

    for (i = 0; i < g_nents; i++)
    {
        if (strcmp(g_ents[i].name, name) == 0)
        {
            g_sel = i;
            explorer_clamp_view();
            return;
        }
    }
}

static void report_errno(const char *what, const char *name)
{
    char msg[EXPLORER_PATH_MAX];
    unsigned long n = 0;
    const char *p;
    const char *tail;

    for (p = what; *p != '\0' && n + 2 < sizeof(msg); p++)
        msg[n++] = *p;
    msg[n++] = ' ';
    for (p = name; *p != '\0' && n + 2 < sizeof(msg); p++)
        msg[n++] = *p;
    msg[n++] = ':';
    msg[n] = '\0';

    if (errno == EEXIST)
        tail = explorer_tr(EXSTR_ERR_EXISTS);
    else if (errno == ENOENT)
        tail = explorer_tr(EXSTR_ERR_NOT_FOUND);
    else if (errno == ENOTEMPTY)
        tail = explorer_tr(EXSTR_ERR_NOT_EMPTY);
    else if (errno == EISDIR)
        tail = explorer_tr(EXSTR_ERR_IS_DIR);
    else if (errno == ENOTSUP)
        tail = explorer_tr(EXSTR_ERR_ROFS);
    else if (errno == ENOSPC)
        tail = explorer_tr(EXSTR_ERR_NOSPC);
    else if (errno == EBUSY)
        tail = explorer_tr(EXSTR_ERR_BUSY);
    else
        tail = explorer_tr(EXSTR_ERR_FAILED);
    for (p = tail; *p != '\0' && n + 1 < sizeof(msg); p++)
        msg[n++] = *p;
    msg[n] = '\0';
    explorer_status_set(msg);
}

static int prompt_commit(void)
{
    char path[EXPLORER_PATH_MAX];
    char target[EXPLORER_PATH_MAX];
    int is_dir = 0;

    g_prompt_buf[g_prompt_len] = '\0';
    if (g_prompt_len == 0)
        return -1;

    if (g_prompt_kind == EXPLORER_PROMPT_MKDIR)
    {
        if (join_path(g_path, g_prompt_buf, path, sizeof(path)) != 0)
        {
            explorer_status_set(explorer_tr(EXSTR_MKDIR_TOO_LONG));
            return -1;
        }
        if (mkdir(path, 0755) != 0)
        {
            report_errno(explorer_tr(EXSTR_OP_MKDIR), g_prompt_buf);
            return -1;
        }
        explorer_reload();
        select_by_name(g_prompt_buf);
        explorer_status_set(explorer_tr(EXSTR_CREATED));
        return 0;
    }

    if (explorer_sel_path(path, sizeof(path), &is_dir) != 0)
        return -1;

    if (g_prompt_kind == EXPLORER_PROMPT_RENAME)
    {
        if (join_path(g_path, g_prompt_buf, target, sizeof(target)) != 0)
        {
            explorer_status_set(explorer_tr(EXSTR_RENAME_TOO_LONG));
            return -1;
        }
        if (rename(path, target) != 0)
        {
            report_errno(explorer_tr(EXSTR_OP_RENAME), g_prompt_buf);
            return -1;
        }
        explorer_reload();
        select_by_name(g_prompt_buf);
        explorer_status_set(explorer_tr(EXSTR_RENAMED));
        return 0;
    }

    if (is_dir)
    {
        if (rmdir(path) != 0)
        {
            report_errno(explorer_tr(EXSTR_OP_RMDIR), g_prompt_buf);
            return -1;
        }
    }
    else if (unlink(path) != 0)
    {
        report_errno(explorer_tr(EXSTR_OP_RM), g_prompt_buf);
        return -1;
    }
    explorer_reload();
    explorer_status_set(explorer_tr(EXSTR_DELETED));
    return 0;
}

int explorer_prompt_begin(int kind)
{
    const char *name;

    g_prompt_kind = EXPLORER_PROMPT_NONE;
    g_prompt_len = 0;
    g_prompt_buf[0] = '\0';
    if (kind == EXPLORER_PROMPT_NONE)
        return 0;
    if (g_is_root || g_sel < 0 || g_sel >= g_nents)
    {
        explorer_status_set(explorer_tr(EXSTR_SELECT_ITEM));
        return -1;
    }
    name = g_ents[g_sel].name;
    if (kind == EXPLORER_PROMPT_RENAME)
    {
        while (name[g_prompt_len] != '\0' && g_prompt_len + 1 < EXPLORER_PROMPT_MAX)
        {
            g_prompt_buf[g_prompt_len] = name[g_prompt_len];
            g_prompt_len++;
        }
    }
    g_prompt_kind = kind;
    return 0;
}

/* 返回 1=画面需重绘；0=无变化 */
int explorer_prompt_key(uint16_t code)
{
    char ch;

    if (g_prompt_kind == EXPLORER_PROMPT_NONE)
        return 0;
    switch (code)
    {
    case INPUT_KEY_ESC:
        g_prompt_kind = EXPLORER_PROMPT_NONE;
        explorer_status_set("");
        return 1;
    case INPUT_KEY_BACKSPACE:
        if (g_prompt_len > 0)
        {
            g_prompt_len--;
            while (g_prompt_len > 0 &&
                   ((unsigned char)g_prompt_buf[g_prompt_len] & 0xC0) == 0x80)
                g_prompt_len--;
            g_prompt_buf[g_prompt_len] = '\0';
        }
        return 1;
    case INPUT_KEY_ENTER:
        prompt_commit();
        g_prompt_kind = EXPLORER_PROMPT_NONE;
        return 1;
    default:
        break;
    }
    if (g_prompt_kind == EXPLORER_PROMPT_DELETE)
        return 0;
    ch = input_key_to_ascii_shift(code, g_shift);
    if (ch == 0 || ch == '/')
        return 0;
    if (g_prompt_len + 1 >= EXPLORER_PROMPT_MAX)
        return 0;
    g_prompt_buf[g_prompt_len++] = ch;
    g_prompt_buf[g_prompt_len] = '\0';
    return 1;
}

static int explorer_prompt_text_cp(uint32_t cp)
{
    char tmp[4];
    unsigned long nb;
    unsigned long i;

    if (g_prompt_kind == EXPLORER_PROMPT_NONE ||
        g_prompt_kind == EXPLORER_PROMPT_DELETE)
        return 0;
    if (cp < 0x20u || cp == 0x7Fu)
        return 0;
    nb = input_utf8_encode(cp, tmp);
    if (g_prompt_len + nb + 1 > EXPLORER_PROMPT_MAX)
        return 0;
    for (i = 0; i < nb; i++)
        g_prompt_buf[g_prompt_len++] = tmp[i];
    g_prompt_buf[g_prompt_len] = '\0';
    return 1;
}

static int on_key_press(uint16_t code)
{
    int dirty = 0;

    if (g_prompt_kind != EXPLORER_PROMPT_NONE)
    {
        if (explorer_prompt_key(code) == 0)
            return 0;
        if (full_redraw() != 0)
            return -1;
        g_frame_inflight = 1;
        return 0;
    }

    switch (code)
    {
    case INPUT_KEY_UP:
        explorer_move_sel(-1);
        dirty = 1;
        break;
    case INPUT_KEY_DOWN:
        explorer_move_sel(1);
        dirty = 1;
        break;
    case INPUT_KEY_ENTER:
        explorer_open_sel();
        dirty = 1;
        break;
    case INPUT_KEY_BACKSPACE:
        explorer_back();
        dirty = 1;
        break;
    case INPUT_KEY_DELETE:
        explorer_prompt_begin(EXPLORER_PROMPT_DELETE);
        dirty = 1;
        break;
    case INPUT_KEY_N:
        explorer_prompt_begin(EXPLORER_PROMPT_MKDIR);
        dirty = 1;
        break;
    case INPUT_KEY_R:
        explorer_prompt_begin(EXPLORER_PROMPT_RENAME);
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
    g_lang = csos_lang_load();
    if (explorer_handshake() != 0)
    {
        exit(1);
    }
    explorer_to_root();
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
                    g_lang = (int)payload[0];
                    g_status[0] = '\0';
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
                    if (g_cols == 0 || g_rows < 3)
                        goto reconnect;
                    /* 纯移动窗口只更新坐标，不整窗重绘；否则拖动会反复
                     * FILL 整窗，compositor 可能把半成品上屏造成闪烁。 */
                    if (g_cols != ocols || g_rows != orows ||
                        g_ww != oww || g_wh != owh)
                    {
                        explorer_clamp_view();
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
                        if (g_drag && g_prompt_kind == EXPLORER_PROMPT_NONE)
                        {
                            long cx = (long)g_ax - (long)g_wx;

                            g_drag_ms = evs[k].time_ms;
                            if (cx < 0)
                                cx = 0;
                            if (explorer_drag_to((uint32_t)cx) != 0)
                                drag_dirty = 1;
                        }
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
                            else if (g_drag)
                            {
                                g_drag = 0;
                            }
                            g_mbuttons =
                                evs[k].value
                                    ? g_mbuttons | 0x01u
                                    : g_mbuttons & (uint32_t)~0x01u;
                        }
                        else if (evs[k].value == INPUT_KEY_PRESS)
                        {
                            if (evs[k].code == INPUT_KEY_LEFTSHIFT ||
                                evs[k].code == INPUT_KEY_RIGHTSHIFT)
                                g_shift = 1;
                            else if (on_key_press(evs[k].code) != 0)
                                goto reconnect;
                        }
                        else if (evs[k].code == INPUT_KEY_LEFTSHIFT ||
                                 evs[k].code == INPUT_KEY_RIGHTSHIFT)
                        {
                            g_shift = 0;
                        }
                    }
                    else if (evs[k].type == INPUT_EV_TEXT)
                    {
                        if (explorer_prompt_text_cp((uint32_t)evs[k].value))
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
        if (explorer_handshake() != 0)
        {
            exit(1);
        }
        explorer_to_root();
        if (full_redraw() != 0)
            exit(1);
        g_frame_inflight = 1;
    }
    return 0;
}
