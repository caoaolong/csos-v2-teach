#include "notepad.h"
#include <stdio.h>
#include <errno.h>
#include <widgets/utf8.h>


int g_lang;

/* 每项：{English, 简体中文}，索引与 notepad.h 的 NPSTR_* 对应 */
static const char *const g_notepad_i18n[][2] = {
    {"New", "新建"},
    {"Open", "打开"},
    {"Save", "保存"},
    {"Save As", "另存为"},
    {"Open: ", "打开: "},
    {"Save as: ", "另存为: "},
    {"Ctrl+N New  Ctrl+O Open  Ctrl+S Save", "Ctrl+N 新建  Ctrl+O 打开  Ctrl+S 保存"},
    {"Ln ", "行 "},
    {", Col ", ", 列 "},
    {"New file", "新文件"},
    {"Opened", "已打开"},
    {"Saved", "已保存"},
    {"file too large", "文件过大"},
    {"empty file name", "文件名为空"},
    {"Canceled", "已取消"},
    {"buffer full", "缓冲区已满"},
    {"open", "打开"},
    {"read", "读取"},
    {"save", "保存"},
    {"not found", "不存在"},
    {"permission denied", "权限不足"},
    {"is a directory", "是目录"},
    {"disk full", "磁盘已满"},
    {"name too long", "名称过长"},
    {"failed", "失败"},
};

const char *notepad_tr(int id)
{
    if (id < 0 || id >= NPSTR_COUNT)
        return "";
    return g_notepad_i18n[id][g_lang ? 1 : 0];
}

uint32_t g_wx;
uint32_t g_wy;
uint32_t g_ww;
uint32_t g_wh;
uint32_t g_cols;
uint32_t g_rows;
uint32_t g_cw = COMP_FONT_W;
uint32_t g_ch = COMP_FONT_H;

static int g_cursor_shape = -1;

static const uint8_t g_btn_str_ids[NP_BTN_COUNT] = {
    NPSTR_BTN_NEW, NPSTR_BTN_OPEN, NPSTR_BTN_SAVE, NPSTR_BTN_SAVEAS
};

void cw_fill(uint32_t x, uint32_t y, uint32_t w, uint32_t h, uint32_t color)
{
    (void)send_fill(x, y, w, h, color);
}

void cw_text(uint32_t x, uint32_t y, uint32_t color,
             const char *s, unsigned long n)
{
    (void)send_text(x, y, color, s, n);
}

int send_fill(uint32_t x, uint32_t y, uint32_t w, uint32_t h, uint32_t color)
{
    uint8_t p[20];

    p[0] = (uint8_t)x;
    p[1] = (uint8_t)(x >> 8);
    p[2] = (uint8_t)(x >> 16);
    p[3] = (uint8_t)(x >> 24);
    p[4] = (uint8_t)y;
    p[5] = (uint8_t)(y >> 8);
    p[6] = (uint8_t)(y >> 16);
    p[7] = (uint8_t)(y >> 24);
    p[8] = (uint8_t)w;
    p[9] = (uint8_t)(w >> 8);
    p[10] = (uint8_t)(w >> 16);
    p[11] = (uint8_t)(w >> 24);
    p[12] = (uint8_t)h;
    p[13] = (uint8_t)(h >> 8);
    p[14] = (uint8_t)(h >> 16);
    p[15] = (uint8_t)(h >> 24);
    p[16] = (uint8_t)color;
    p[17] = (uint8_t)(color >> 8);
    p[18] = (uint8_t)(color >> 16);
    p[19] = (uint8_t)(color >> 24);
    return (int)comp_send(g_cmdfd, COMP_MSG_FILL, p, sizeof(p));
}

int send_text(uint32_t x, uint32_t y, uint32_t color,
              const char *s, unsigned long n)
{
    uint8_t p[14 + 512];
    unsigned long i;

    if (n > 512)
        n = 512;
    p[0] = (uint8_t)x;
    p[1] = (uint8_t)(x >> 8);
    p[2] = (uint8_t)(x >> 16);
    p[3] = (uint8_t)(x >> 24);
    p[4] = (uint8_t)y;
    p[5] = (uint8_t)(y >> 8);
    p[6] = (uint8_t)(y >> 16);
    p[7] = (uint8_t)(y >> 24);
    p[8] = (uint8_t)color;
    p[9] = (uint8_t)(color >> 8);
    p[10] = (uint8_t)(color >> 16);
    p[11] = (uint8_t)(color >> 24);
    p[12] = (uint8_t)n;
    p[13] = (uint8_t)(n >> 8);
    for (i = 0; i < n; i++)
        p[14 + i] = (uint8_t)s[i];
    return (int)comp_send(g_cmdfd, COMP_MSG_TEXT, p, 14 + n);
}

void notepad_button_rect(int idx, uint32_t *x, uint32_t *y, uint32_t *w,
                         uint32_t *h)
{
    uint32_t s = g_cw / 8;
    uint32_t gap;
    uint32_t bx;
    uint32_t bw;
    uint32_t bh;

    if (s < 1)
        s = 1;
    gap = 4 * s;
    bw = 9 * g_cw;
    bh = g_ch > 4 * s ? g_ch - 4 * s : g_ch;
    bx = 4 * s + (uint32_t)idx * (bw + gap);
    if (x != NULL)
        *x = bx;
    if (y != NULL)
        *y = 2 * s;
    if (w != NULL)
        *w = bw;
    if (h != NULL)
        *h = bh;
}

int notepad_button_at(int cx, int cy)
{
    int i;
    uint32_t s = g_cw / 8;

    if (cx < 0 || cy < 0 || cy >= (int)g_ch)
        return -1;
    if (s < 1)
        s = 1;
    for (i = 0; i < NP_BTN_COUNT; i++)
    {
        uint32_t bx;
        uint32_t by;
        uint32_t bw;
        uint32_t bh;

        notepad_button_rect(i, &bx, &by, &bw, &bh);
        if ((uint32_t)cx >= bx && (uint32_t)cx < bx + bw &&
            (uint32_t)cy >= by && (uint32_t)cy < by + bh)
            return i;
    }
    return -1;
}

void notepad_update_layout(void)
{
    uint32_t top = g_ch;
    uint32_t bottom = g_rows > 1 ? g_ch : 0;
    uint32_t ta_h;
    uint32_t s = g_cw / 8;

    if (s < 1)
        s = 1;
    if (g_rows > 2)
        ta_h = (g_rows - 2) * g_ch;
    else
        ta_h = g_wh > top + bottom ? g_wh - top - bottom : g_ch;
    g_ta.x = 0;
    g_ta.y = top;
    g_ta.w = g_ww;
    g_ta.h = ta_h;
    g_ta.cell_w = (uint8_t)g_cw;
    g_ta.cell_h = (uint8_t)g_ch;
    g_ta.buf = g_text_buf;
    g_ta.cap = NP_TEXT_CAP;
    if (g_prompt_kind != NP_PROMPT_NONE)
    {
        const char *prefix = notepad_tr(g_prompt_kind == NP_PROMPT_OPEN
                                            ? NPSTR_PROMPT_OPEN
                                            : NPSTR_PROMPT_SAVEAS);
        uint32_t plen = cw_disp_cells(prefix, cw_strlen(prefix));
        uint32_t px;
        uint32_t py = (g_rows > 0 ? g_rows - 1 : 0) * g_ch;
        uint32_t margin = 4 * s;

        px = margin + plen * g_cw;
        if (px >= g_ww)
            px = g_ww;
        g_prompt_in.x = px;
        g_prompt_in.y = py;
        g_prompt_in.w = g_ww > px + margin ? g_ww - px - margin : 0;
        g_prompt_in.h = g_ch;
        g_prompt_in.cell_w = (uint8_t)g_cw;
        g_prompt_in.cell_h = (uint8_t)g_ch;
        g_prompt_in.buf = g_path_buf;
        g_prompt_in.cap = NP_PATH_MAX;
        g_prompt_in.focused = 1;
        g_prompt_in.muted = 0;
        g_prompt_in.bg = NP_TOOL_BG;
        g_prompt_in.border = 0;
        g_prompt_in.fg = NP_FG;
        g_prompt_in.cursor_c = 0x00FFFFFFu;
    }
}

int notepad_textarea_hit(int cx, int cy)
{
    notepad_update_layout();
    return cw_textarea_hit(&g_ta, (uint32_t)cx, (uint32_t)cy);
}

int notepad_prompt_hit(int cx, int cy)
{
    if (g_prompt_kind == NP_PROMPT_NONE)
        return 0;
    notepad_update_layout();
    return cw_input_hit(&g_prompt_in, (uint32_t)cx, (uint32_t)cy);
}

void notepad_sync_cursor(void)
{
    int shape = COMP_CURSOR_ARROW;
    int ux = g_ax - (int)g_wx;
    int uy = g_ay - (int)g_wy;

    notepad_update_layout();
    if (ux >= 0 && uy >= 0 && ux < (int)g_ww && uy < (int)g_wh)
    {
        if (g_prompt_kind != NP_PROMPT_NONE &&
            cw_input_hit(&g_prompt_in, (uint32_t)ux, (uint32_t)uy))
            shape = COMP_CURSOR_IBEAM;
        else if (notepad_button_at(ux, uy) >= 0)
            shape = COMP_CURSOR_HAND;
        else if (cw_textarea_hit(&g_ta, (uint32_t)ux, (uint32_t)uy))
            shape = COMP_CURSOR_IBEAM;
    }
    if (shape == g_cursor_shape)
        return;
    g_cursor_shape = shape;
    comp_set_cursor(g_cmdfd, shape);
}

static int draw_toolbar(void)
{
    cw_panel_t p;
    uint32_t s = g_cw / 8;
    uint32_t last_x = 0;
    uint32_t last_w = 0;
    int i;

    if (s < 1)
        s = 1;
    cw_panel_init(&p, 0, 0, g_ww, g_ch, (uint8_t)g_cw);
    p.base = NP_TOOL_BG;
    p.hi = 0x002F2F2Fu;
    p.border = 0x003A3A3Au;
    p.surround = NP_BG;
    cw_panel_paint(&p);
    for (i = 0; i < NP_BTN_COUNT; i++)
    {
        uint32_t bx;
        uint32_t by;
        uint32_t bw;
        uint32_t bh;
        uint32_t tw;
        uint32_t tx;
        const char *t = notepad_tr(g_btn_str_ids[i]);
        unsigned long n = cw_strlen(t);

        notepad_button_rect(i, &bx, &by, &bw, &bh);
        cw_panel_init(&p, bx, by, bw, bh, (uint8_t)g_cw);
        p.base = 0x00303030u;
        p.hi = 0x002F2F2Fu;
        p.border = 0x003A3A3Au;
        p.surround = NP_TOOL_BG;
        cw_panel_paint(&p);
        tw = cw_disp_cells(t, n) * g_cw;
        tx = bx + (bw > tw ? (bw - tw) / 2 : 0);
        cw_text(tx, 0, NP_FG, t, n);
        last_x = bx;
        last_w = bw;
    }
    {
        uint32_t start = last_x + last_w + 8 * s;
        uint32_t avail;
        uint32_t maxc;
        unsigned long plen = strlen(g_path_buf);
        unsigned long n;

        if (start >= g_ww)
            return 0;
        avail = g_ww - start - 4 * s;
        maxc = avail / g_cw;
        if (maxc == 0)
            return 0;
        n = cw_fit_bytes(g_path_buf, plen, maxc);
        if (g_dirty && n == plen && maxc > cw_disp_cells(g_path_buf, n) + 1)
        {
            char tmp[NP_PATH_MAX + 4];
            unsigned long k;

            for (k = 0; k < n && k + 3 < sizeof(tmp); k++)
                tmp[k] = g_path_buf[k];
            tmp[k++] = ' ';
            tmp[k++] = '*';
            cw_text(start, 0, NP_DIM, tmp, k);
        }
        else
        {
            cw_text(start, 0, NP_DIM, g_path_buf, n);
        }
    }
    return 0;
}

static int draw_status(void)
{
    cw_panel_t p;
    uint32_t s = g_cw / 8;
    uint32_t y = (g_rows > 0 ? g_rows - 1 : 0) * g_ch;
    uint32_t margin;

    if (s < 1)
        s = 1;
    margin = 4 * s;
    cw_panel_init(&p, 0, y, g_ww, g_ch, (uint8_t)g_cw);
    p.base = NP_TOOL_BG;
    p.border = 0x003A3A3Au;
    p.surround = NP_BG;
    cw_panel_paint(&p);
    if (g_prompt_kind != NP_PROMPT_NONE)
    {
        const char *prefix = notepad_tr(g_prompt_kind == NP_PROMPT_OPEN
                                            ? NPSTR_PROMPT_OPEN
                                            : NPSTR_PROMPT_SAVEAS);
        unsigned long n = cw_strlen(prefix);

        cw_text(margin, y, NP_DIM, prefix, n);
        cw_input_paint(&g_prompt_in);
        return 0;
    }
    {
        const char *left = g_status[0] != '\0'
                               ? g_status
                               : notepad_tr(NPSTR_HINT);
        unsigned long n = cw_strlen(left);
        unsigned long line = 0;
        unsigned long col = 0;
        char pos[32];
        unsigned long pn = 0;
        unsigned long pos_cells;
        unsigned long ncopy;

        cw_textarea_get_cursor(&g_ta, &line, &col);
        {
            char rev[16];
            int ri = 0;
            unsigned long v = line + 1;
            const char *a = notepad_tr(NPSTR_LN);
            const char *b = notepad_tr(NPSTR_COL);

            while (*a != '\0' && pn + 1 < sizeof(pos))
                pos[pn++] = *a++;
            if (v == 0)
                rev[ri++] = '0';
            while (v > 0)
            {
                rev[ri++] = (char)('0' + v % 10);
                v /= 10;
            }
            while (ri > 0 && pn + 1 < sizeof(pos))
                pos[pn++] = rev[--ri];
            while (*b != '\0' && pn + 1 < sizeof(pos))
                pos[pn++] = *b++;
            v = col + 1;
            ri = 0;
            if (v == 0)
                rev[ri++] = '0';
            while (v > 0)
            {
                rev[ri++] = (char)('0' + v % 10);
                v /= 10;
            }
            while (ri > 0 && pn + 1 < sizeof(pos))
                pos[pn++] = rev[--ri];
        }
        ncopy = cw_fit_bytes(left, n, g_cols);
        pos_cells = cw_disp_cells(pos, pn);
        cw_text(margin, y, NP_DIM, left, ncopy);
        if (pos_cells + 2 < (unsigned long)g_cols)
        {
            uint32_t px = g_ww - (uint32_t)(pos_cells + 2) * g_cw;
            if (px > margin + (uint32_t)cw_disp_cells(left, ncopy) * g_cw +
                         2 * g_cw)
                cw_text(px, y, NP_DIM, pos, pn);
        }
    }
    return 0;
}

int full_redraw(void)
{
    int rc = 0;

    notepad_update_layout();
    if (comp_begin_frame(g_cmdfd) != 0)
        return -1;
    if (send_fill(0, 0, g_ww, g_wh, NP_BG) != 0)
    {
        rc = -1;
        goto done;
    }
    if (draw_toolbar() != 0)
    {
        rc = -1;
        goto done;
    }
    cw_textarea_paint(&g_ta);
    if (draw_status() != 0)
        rc = -1;
done:
    if (rc == 0 && comp_end_frame(g_cmdfd) != 0)
        rc = -1;
    return rc;
}
