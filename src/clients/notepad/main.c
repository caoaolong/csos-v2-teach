#include "notepad.h"
#include <stdio.h>
#include <errno.h>
#include <string.h>
#include <unistd.h>


static bool g_frame_inflight;
static bool g_expose_pending;

char g_text_buf[NP_TEXT_CAP];
cw_textarea_t g_ta;
char g_path_buf[NP_PATH_MAX];
cw_input_t g_prompt_in;
int g_prompt_kind = NP_PROMPT_NONE;
bool g_dirty;
char g_status[128];
static char g_file_tmp[NP_TEXT_CAP];

int g_ax;
int g_ay;
uint32_t g_mbuttons;
uint32_t g_focused;
bool g_shift;
bool g_ctrl;

static void set_default_path(void)
{
    const char *p = "/tmp/note.txt";
    unsigned long i = 0;

    while (p[i] != '\0' && i + 1 < sizeof(g_path_buf))
    {
        g_path_buf[i] = p[i];
        i++;
    }
    g_path_buf[i] = '\0';
}

void notepad_status_set(const char *s)
{
    unsigned long i = 0;

    if (s == NULL)
        s = "";
    while (s[i] != '\0' && i + 1 < sizeof(g_status))
    {
        g_status[i] = s[i];
        i++;
    }
    g_status[i] = '\0';
}

static void report_errno(const char *what, int err)
{
    char msg[128];
    unsigned long n = 0;
    const char *tail;
    const char *p;

    for (p = what; p != NULL && *p != '\0' && n + 1 < sizeof(msg); p++)
        msg[n++] = *p;
    if (n + 1 < sizeof(msg))
        msg[n++] = ':';
    if (n + 1 < sizeof(msg))
        msg[n++] = ' ';
    if (err == ENOENT)
        tail = notepad_tr(NPSTR_ERR_NOT_FOUND);
    else if (err == EACCES || err == EPERM)
        tail = notepad_tr(NPSTR_ERR_PERM);
    else if (err == EISDIR)
        tail = notepad_tr(NPSTR_ERR_ISDIR);
    else if (err == ENOSPC)
        tail = notepad_tr(NPSTR_ERR_NOSPC);
    else if (err == ENAMETOOLONG)
        tail = notepad_tr(NPSTR_ERR_NAME_LONG);
    else
        tail = notepad_tr(NPSTR_ERR_FAILED);
    for (p = tail; *p != '\0' && n + 1 < sizeof(msg); p++)
        msg[n++] = *p;
    msg[n] = '\0';
    notepad_status_set(msg);
}

void notepad_new_document(void)
{
    cw_textarea_clear(&g_ta);
    set_default_path();
    g_prompt_kind = NP_PROMPT_NONE;
    g_dirty = 0;
    notepad_status_set(notepad_tr(NPSTR_NEW_FILE));
    notepad_update_layout();
}

static int file_load(const char *path)
{
    int fd;
    unsigned long total = 0;
    int err = 0;

    fd = open(path, O_RDONLY, 0);
    if (fd < 0)
    {
        report_errno(notepad_tr(NPSTR_OP_OPEN), errno);
        return -1;
    }
    for (;;)
    {
        ssize_t n;

        if (total + 1 >= sizeof(g_file_tmp))
        {
            char extra;
            ssize_t more;

            do
            {
                more = read(fd, &extra, 1);
            } while (more < 0 && errno == EINTR);
            if (more > 0)
            {
                close(fd);
                notepad_status_set(notepad_tr(NPSTR_FILE_TOO_LARGE));
                return -1;
            }
            break;
        }
        n = read(fd, g_file_tmp + total, sizeof(g_file_tmp) - 1 - total);
        if (n < 0)
        {
            if (errno == EINTR)
                continue;
            err = errno;
            break;
        }
        if (n == 0)
            break;
        total += (unsigned long)n;
    }
    close(fd);
    if (err != 0)
    {
        report_errno(notepad_tr(NPSTR_OP_READ), err);
        return -1;
    }
    g_file_tmp[total] = '\0';
    cw_textarea_set_text(&g_ta, g_file_tmp, total);
    g_dirty = 0;
    notepad_status_set(notepad_tr(NPSTR_OPENED));
    notepad_update_layout();
    return 0;
}

static int file_save(const char *path)
{
    int fd;
    unsigned long off = 0;
    int err = 0;

    fd = open(path, O_WRONLY | O_CREAT | O_TRUNC, 0644);
    if (fd < 0)
    {
        report_errno(notepad_tr(NPSTR_OP_SAVE), errno);
        return -1;
    }
    while (off < g_ta.len)
    {
        ssize_t w = write(fd, g_ta.buf + off, g_ta.len - off);

        if (w < 0)
        {
            if (errno == EINTR)
                continue;
            err = errno;
            break;
        }
        if (w == 0)
        {
            err = EIO;
            break;
        }
        off += (unsigned long)w;
    }
    if (close(fd) != 0 && err == 0)
        err = errno;
    if (err != 0)
    {
        report_errno(notepad_tr(NPSTR_OP_SAVE), err);
        return -1;
    }
    g_dirty = 0;
    notepad_status_set(notepad_tr(NPSTR_SAVED));
    return 0;
}

static int save_current(void)
{
    if (g_path_buf[0] == '\0')
        set_default_path();
    return file_save(g_path_buf);
}

int notepad_prompt_begin(int kind)
{
    if (g_path_buf[0] == '\0')
        set_default_path();
    g_prompt_kind = kind;
    cw_input_init(&g_prompt_in, 0, 0, 0, 0, g_path_buf, sizeof(g_path_buf),
                  (uint8_t)g_cw, (uint8_t)g_ch);
    g_prompt_in.focused = 1;
    g_prompt_in.muted = 0;
    g_prompt_in.bg = NP_TOOL_BG;
    g_prompt_in.border = 0;
    g_prompt_in.fg = NP_FG;
    g_prompt_in.cursor_c = 0x00FFFFFFu;
    g_status[0] = '\0';
    notepad_update_layout();
    return 0;
}

static void prompt_commit(void)
{
    int kind = g_prompt_kind;

    if (g_prompt_in.len == 0)
    {
        g_prompt_kind = NP_PROMPT_NONE;
        notepad_status_set(notepad_tr(NPSTR_EMPTY_FILENAME));
        return;
    }
    g_path_buf[g_prompt_in.len] = '\0';
    g_prompt_kind = NP_PROMPT_NONE;
    if (kind == NP_PROMPT_OPEN)
        (void)file_load(g_path_buf);
    else
        (void)file_save(g_path_buf);
    notepad_update_layout();
}

static int prompt_key(uint16_t code)
{
    char ch;

    switch (code)
    {
    case INPUT_KEY_ESC:
        g_prompt_kind = NP_PROMPT_NONE;
        notepad_status_set(notepad_tr(NPSTR_CANCELED));
        return 1;
    case INPUT_KEY_ENTER:
        prompt_commit();
        return 1;
    case INPUT_KEY_BACKSPACE:
        cw_input_backspace(&g_prompt_in);
        return 1;
    case INPUT_KEY_DELETE:
        cw_input_delete(&g_prompt_in);
        return 1;
    case INPUT_KEY_LEFT:
        cw_input_move_left(&g_prompt_in);
        return 1;
    case INPUT_KEY_RIGHT:
        cw_input_move_right(&g_prompt_in);
        return 1;
    default:
        break;
    }
    ch = input_key_to_ascii_shift(code, g_shift);
    if (ch >= 0x20 && ch <= 0x7E)
    {
        (void)cw_input_putc(&g_prompt_in, ch);
        return 1;
    }
    return 0;
}

static int edit_key(uint16_t code)
{
    char ch;

    switch (code)
    {
    case INPUT_KEY_BACKSPACE:
        cw_textarea_backspace(&g_ta);
        g_dirty = 1;
        g_status[0] = '\0';
        return 1;
    case INPUT_KEY_DELETE:
        cw_textarea_delete(&g_ta);
        g_dirty = 1;
        g_status[0] = '\0';
        return 1;
    case INPUT_KEY_ENTER:
        (void)cw_textarea_putc(&g_ta, '\n');
        g_dirty = 1;
        g_status[0] = '\0';
        return 1;
    case INPUT_KEY_TAB:
        if (!cw_textarea_putc(&g_ta, '\t'))
            notepad_status_set(notepad_tr(NPSTR_BUFFER_FULL));
        else
        {
            g_dirty = 1;
            g_status[0] = '\0';
        }
        return 1;
    case INPUT_KEY_LEFT:
        cw_textarea_move_left(&g_ta);
        return 1;
    case INPUT_KEY_RIGHT:
        cw_textarea_move_right(&g_ta);
        return 1;
    case INPUT_KEY_UP:
        cw_textarea_move_up(&g_ta);
        return 1;
    case INPUT_KEY_DOWN:
        cw_textarea_move_down(&g_ta);
        return 1;
    default:
        break;
    }
    ch = input_key_to_ascii_shift(code, g_shift);
    if (ch >= 0x20 && ch <= 0x7E)
    {
        if (!cw_textarea_putc(&g_ta, ch))
            notepad_status_set(notepad_tr(NPSTR_BUFFER_FULL));
        else
        {
            g_dirty = 1;
            g_status[0] = '\0';
        }
        return 1;
    }
    return 0;
}

static int insert_text_cp(uint32_t cp)
{
    char tmp[4];
    unsigned long nb;
    unsigned long i;

    if (cp < 0x20u || cp == 0x7Fu)
        return 0;
    nb = input_utf8_encode(cp, tmp);
    if (g_prompt_kind != NP_PROMPT_NONE)
    {
        for (i = 0; i < nb; i++)
        {
            if (!cw_input_putc(&g_prompt_in, tmp[i]))
                return 0;
        }
        return 1;
    }
    for (i = 0; i < nb; i++)
    {
        if (!cw_textarea_putc(&g_ta, tmp[i]))
        {
            notepad_status_set(notepad_tr(NPSTR_BUFFER_FULL));
            return 0;
        }
    }
    g_dirty = 1;
    g_status[0] = '\0';
    return 1;
}

static int click_at(int cx, int cy)
{
    int btn;

    if (g_prompt_kind != NP_PROMPT_NONE)
    {
        if (!notepad_prompt_hit(cx, cy))
        {
            g_prompt_kind = NP_PROMPT_NONE;
            notepad_status_set(notepad_tr(NPSTR_CANCELED));
        }
        return 1;
    }
    btn = notepad_button_at(cx, cy);
    if (btn >= 0)
    {
        switch (btn)
        {
        case NP_BTN_NEW:
            notepad_new_document();
            break;
        case NP_BTN_OPEN:
            notepad_prompt_begin(NP_PROMPT_OPEN);
            break;
        case NP_BTN_SAVE:
            (void)save_current();
            break;
        case NP_BTN_SAVEAS:
            notepad_prompt_begin(NP_PROMPT_SAVE_AS);
            break;
        default:
            break;
        }
        return 1;
    }
    if (notepad_textarea_hit(cx, cy))
    {
        cw_textarea_set_cursor_at(&g_ta, (uint32_t)cx, (uint32_t)cy);
        return 1;
    }
    return 0;
}

int main()
{
    g_lang = csos_lang_load();
    set_default_path();
    g_status[0] = '\0';
    if (notepad_handshake() != 0)
    {
        exit(1);
    }
    cw_textarea_init(&g_ta, 0, g_ch, g_ww, g_wh > 2 * g_ch ? g_wh - 2 * g_ch : g_ch,
                     g_text_buf, sizeof(g_text_buf), (uint8_t)g_cw, (uint8_t)g_ch);
    g_ta.fg = NP_FG;
    g_ta.fg_dim = NP_DIM;
    g_ta.bg = NP_FIELD_BG;
    g_ta.border = 0x003A3A3Au;
    g_ta.cursor_c = 0x00FFFFFFu;
    notepad_update_layout();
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
                    g_expose_pending = 1;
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
                    if (g_cols == 0 || g_rows < 2)
                        goto reconnect;
                    if (g_cols != ocols || g_rows != orows ||
                        g_ww != oww || g_wh != owh)
                    {
                        notepad_update_layout();
                        if (full_redraw() != 0)
                            goto reconnect;
                        g_frame_inflight = 1;
                    }
                }
                notepad_sync_cursor();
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
                    notepad_sync_cursor();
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
                int dirty = 0;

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
                                    dirty = 1;
                            }
                            g_mbuttons = evs[k].value
                                             ? g_mbuttons | 0x01u
                                             : g_mbuttons & (uint32_t)~0x01u;
                        }
                        else if (evs[k].code == INPUT_KEY_LEFTSHIFT ||
                                 evs[k].code == INPUT_KEY_RIGHTSHIFT)
                        {
                            g_shift = evs[k].value ? 1 : 0;
                        }
                        else if (evs[k].code == INPUT_KEY_LEFTCTRL ||
                                 evs[k].code == INPUT_KEY_RIGHTCTRL)
                        {
                            g_ctrl = evs[k].value ? 1 : 0;
                        }
                        else if (evs[k].value == INPUT_KEY_PRESS)
                        {
                            if (g_ctrl)
                            {
                                char ch = input_key_to_ascii_shift(
                                    evs[k].code, 0);

                                if (ch == 'n')
                                {
                                    notepad_new_document();
                                    dirty = 1;
                                }
                                else if (ch == 'o')
                                {
                                    notepad_prompt_begin(NP_PROMPT_OPEN);
                                    dirty = 1;
                                }
                                else if (ch == 's')
                                {
                                    (void)save_current();
                                    dirty = 1;
                                }
                            }
                            else if (g_prompt_kind != NP_PROMPT_NONE)
                            {
                                if (prompt_key(evs[k].code) != 0)
                                    dirty = 1;
                            }
                            else
                            {
                                if (edit_key(evs[k].code) != 0)
                                    dirty = 1;
                            }
                        }
                    }
                    else if (evs[k].type == INPUT_EV_TEXT)
                    {
                        if (insert_text_cp((uint32_t)evs[k].value))
                            dirty = 1;
                    }
                }
                if (dirty)
                {
                    if (full_redraw() != 0)
                        goto reconnect;
                    g_frame_inflight = 1;
                }
                notepad_sync_cursor();
            }
        }
        comp_wait_socket(g_evtfd, -1);
        continue;
    reconnect:
        g_frame_inflight = 0;
        g_expose_pending = 0;
        if (notepad_handshake() != 0)
            exit(1);
        notepad_update_layout();
        if (full_redraw() != 0)
            exit(1);
        g_frame_inflight = 1;
    }
    return 0;
}
