#include "fm.h"
#include <stdio.h>

/* 绘制：经典 Explorer 布局。
 * 行 0 工具栏（[<] [^] + 面包屑）；中部左侧栏 + 右内容列表；
 * 底行状态栏。面板/行/图标全走 cwidget 组件，本文件只做排布与路由数据。 */

uint32_t g_wx;
uint32_t g_wy;
uint32_t g_ww;
uint32_t g_wh;
uint32_t g_cols;
uint32_t g_rows;
uint32_t g_cw = COMP_FONT_W;
uint32_t g_ch = COMP_FONT_H;

uint32_t g_side_w;
uint32_t g_btn_back_x0;
uint32_t g_btn_root_x0;
uint32_t g_btn_w;
int g_nsegs = 0;
uint32_t g_seg_x0[FM_MAX_SEGS];
uint32_t g_seg_x1[FM_MAX_SEGS];
unsigned long g_seg_len[FM_MAX_SEGS];
int g_side_rows = 0;

/* ---- cwidget 宿主原语：FILL/TEXT 直通 compositor ---- */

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
    uint8_t p[14 + 128];
    unsigned long i;

    if (n > 128)
        n = 128;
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

/* 字节数转 "128M"/"512K"/"900"（静态小缓冲，调用方即用） */
static unsigned long fmt_size(uint64_t v, char *out)
{
    char rev[20];
    unsigned long n = 0;
    int ni = 0;
    uint64_t q = v;
    char unit = ' ';

    if (v >= (1ULL << 20) && (v & ((1ULL << 20) - 1)) == 0)
    {
        q = v >> 20;
        unit = 'M';
    }
    else if (v >= 1024 && (v & 1023) == 0)
    {
        q = v >> 10;
        unit = 'K';
    }
    if (q == 0)
        rev[ni++] = '0';
    while (q > 0)
    {
        rev[ni++] = (char)('0' + q % 10);
        q /= 10;
    }
    while (ni > 0)
        out[n++] = rev[--ni];
    if (unit != ' ')
        out[n++] = unit;
    return n;
}

/* 侧栏列数：窗口太窄时收缩，极窄时隐藏 */
static uint32_t side_cols(void)
{
    if (g_cols < 24)
        return 0;
    if (g_cols < 48)
        return 14;
    if (g_cols < 96)
        return 20;
    return 24;
}

/* ---------------- 工具栏 ---------------- */

static int draw_toolbar(void)
{
    cw_panel_t p;
    uint32_t bh = g_ch - 4;
    uint32_t by = 2;
    uint32_t x;

    cw_panel_init(&p, 0, 0, g_ww, g_ch, (uint8_t)g_cw);
    p.base = FM_TOOL_BG;
    p.hi = 0x00404048u;
    p.border = 0x00111118u;
    p.surround = FM_BG;
    p.round = CW_PANEL_SQUARE;
    cw_panel_paint(&p);

    /* [<] 后退一级 */
    g_btn_w = 2 * g_cw;
    x = 4;
    g_btn_back_x0 = x;
    cw_fill(x, by, g_btn_w, bh, 0x00353540u);
    cw_text(x + (g_btn_w - g_cw) / 2, 0, FM_FG, "<", 1);
    x += g_btn_w + 2;
    /* [^] 回此电脑 */
    g_btn_root_x0 = x;
    cw_fill(x, by, g_btn_w, bh, 0x00353540u);
    cw_text(x + (g_btn_w - g_cw) / 2, 0, FM_FG, "^", 1);
    x += g_btn_w + 2 + 4;

    /* 面包屑：This PC > /data > sub ...（记录每段命中区） */
    g_nsegs = 0;
    if (g_nsegs < FM_MAX_SEGS)
    {
        const char *t = "This PC";
        unsigned long n = 0;

        while (t[n] != '\0')
            n++;
        g_seg_x0[0] = x;
        g_seg_x1[0] = x + n * g_cw;
        g_seg_len[0] = 0;
        cw_text(x, 0, g_is_root ? 0x00FFFFFFu : FM_DIM, t, n);
        x = g_seg_x1[0];
        g_nsegs = 1;
    }
    if (!g_is_root)
    {
        unsigned long plen = strlen(g_path);
        unsigned long start = 0;
        char seg[FM_PATH_MAX];

        while (g_nsegs < FM_MAX_SEGS && start < plen)
        {
            unsigned long end;
            unsigned long n = 0;

            /* 一个分量：从 start（含 '/'）到下一 '/' 或串尾 */
            end = start + 1;
            while (end < plen && g_path[end] != '/')
                end++;
            /* 段文本：去掉开头斜杠，裸 "/" 保留斜杠 */
            if (start == 0 && plen == 1)
            {
                seg[n++] = '/';
            }
            else
            {
                unsigned long k = start + (start == 0 ? 1 : 1);

                while (k < end && n + 1 < sizeof(seg))
                    seg[n++] = g_path[k++];
            }
            /* 分隔符 " > " */
            cw_text(x, 0, FM_DIM, " > ", 3);
            x += 3 * g_cw;
            g_seg_x0[g_nsegs] = x;
            cw_text(x, 0, end == plen ? 0x00FFFFFFu : FM_DIM, seg, n);
            x += n * g_cw;
            g_seg_x1[g_nsegs] = x;
            g_seg_len[g_nsegs] = end;
            g_nsegs++;
            start = end;
        }
    }
    return 0;
}

/* ---------------- 侧栏 ---------------- */

static int draw_sidebar(uint32_t y0, uint32_t hgt)
{
    cw_panel_t p;
    uint32_t rows;
    uint32_t i;
    char label[CSOS_PART_MP_MAX];

    cw_panel_init(&p, 0, y0, g_side_w, hgt, (uint8_t)g_cw);
    p.base = FM_SIDE_BG;
    p.border = FM_SIDE_BORDER;
    p.surround = FM_BG;
    cw_panel_paint(&p);

    rows = hgt / g_ch;
    if (rows == 0)
    {
        g_side_rows = 0;
        return 0;
    }
    /* 行 0：This PC */
    {
        cw_row_t r;

        cw_row_init(&r, 0, y0, g_side_w, g_ch, (uint8_t)g_cw, (uint8_t)g_ch);
        r.text = "This PC";
        r.icon = CW_ICON_PC;
        r.icon_bg = FM_SIDE_BG;
        r.icon_c1 = 0x0088AACCu;
        r.icon_c2 = 0x001E3A5Fu;
        r.fg = FM_FG;
        r.state = g_is_root ? CW_ROW_SELECTED : CW_ROW_IDLE;
        cw_row_paint(&r);
        g_side_rows = 1;
    }
    /* 已挂载分区逐个一行 */
    for (i = 0; i < (uint32_t)g_nparts && g_side_rows < rows; i++)
    {
        cw_row_t r;
        unsigned long k = 0;
        int sel = 0;

        if (g_parts[i].mountpoint[0] == '\0')
            continue;
        while (g_parts[i].mountpoint[k] != '\0' && k + 1 < sizeof(label))
        {
            label[k] = g_parts[i].mountpoint[k];
            k++;
        }
        label[k] = '\0';
        if (!g_is_root)
        {
            unsigned long ml = k;

            if (strlen(g_path) >= ml)
            {
                unsigned long j;

                sel = 1;
                for (j = 0; j < ml; j++)
                {
                    if (g_path[j] != label[j])
                    {
                        sel = 0;
                        break;
                    }
                }
            }
        }
        cw_row_init(&r, 0, y0 + (uint32_t)g_side_rows * g_ch, g_side_w, g_ch,
                    (uint8_t)g_cw, (uint8_t)g_ch);
        r.text = label;
        r.icon = CW_ICON_DISK;
        r.icon_bg = FM_SIDE_BG;
        r.icon_c1 = FM_DISK_ICON;
        r.icon_c2 = FM_DISK_ICON2;
        r.fg = FM_DIR_FG;
        r.state = sel ? CW_ROW_SELECTED : CW_ROW_IDLE;
        cw_row_paint(&r);
        g_side_rows++;
    }
    return 0;
}

/* ---------------- 内容列表 ---------------- */

static int draw_content(uint32_t x0, uint32_t y0, uint32_t w, uint32_t hgt)
{
    cw_panel_t p;
    long vis = hgt / (long)g_ch;
    long d;
    long k;

    cw_panel_init(&p, x0, y0, w, hgt, (uint8_t)g_cw);
    p.base = FM_BG;
    p.surround = FM_BG;
    cw_panel_paint(&p);
    if (vis <= 0)
        return 0;

    /* 列头：Name / Size（暗色占位行） */
    {
        cw_row_t r;
        const char *hn = "Name";
        const char *hs = "Size";

        cw_row_init(&r, x0, y0, w, g_ch, (uint8_t)g_cw, (uint8_t)g_ch);
        r.text = hn;
        r.sub = hs;
        r.fg = FM_DIM;
        r.icon_bg = FM_BG;
        r.muted = 1;
        cw_row_paint(&r);
        cw_fill(x0, y0 + g_ch - 1, w, 1, FM_SIDE_BORDER);
    }
    /* 数据行 */
    for (k = 0, d = g_top; k + 1 < vis && d < fm_row_count(); k++, d++)
    {
        cw_row_t r;
        char sz[24];
        unsigned long sn = 0;

        cw_row_init(&r, x0, y0 + (uint32_t)(k + 1) * g_ch, w, g_ch,
                    (uint8_t)g_cw, (uint8_t)g_ch);
        r.icon_bg = FM_BG;
        if (g_is_root)
        {
            csos_part_t *pt = &g_parts[d];

            r.icon = CW_ICON_DISK;
            r.icon_c1 = FM_DISK_ICON;
            r.icon_c2 = FM_DISK_ICON2;
            r.text = pt->name;
            r.fg = pt->mountpoint[0] != '\0' ? FM_FG : FM_DIM;
            r.muted = pt->mountpoint[0] == '\0';
            sn = fmt_size(pt->sectors * 512ULL, sz);
            sz[sn] = '\0';
            r.sub = sz;
        }
        else
        {
            csos_dirent_t *e = &g_ents[d];

            if (e->is_dir)
            {
                r.icon = CW_ICON_FOLDER;
                r.icon_c1 = FM_DIR_ICON;
                r.icon_c2 = FM_DIR_ICON2;
                r.text = e->name;
                r.fg = FM_DIR_FG;
            }
            else
            {
                r.icon = CW_ICON_FILE;
                r.icon_c1 = FM_FILE_ICON;
                r.icon_c2 = FM_FILE_ICON2;
                r.text = e->name;
                r.fg = FM_FG;
                sn = fmt_size(e->size, sz);
                sz[sn] = '\0';
                r.sub = sz;
            }
        }
        r.state = d == g_sel ? CW_ROW_SELECTED : CW_ROW_IDLE;
        cw_row_paint(&r);
        /* 根视图加中列：fstype -> mountpoint */
        if (g_is_root && g_parts[d].mountpoint[0] != '\0')
        {
            char mid[CSOS_PART_FS_MAX + CSOS_PART_MP_MAX + 8];
            unsigned long n = 0;
            const char *fs = g_parts[d].fstype;
            const char *mp = g_parts[d].mountpoint;
            uint32_t mx = x0 + w / 2;

            while (*fs != '\0' && n + 1 < sizeof(mid))
                mid[n++] = *fs++;
            mid[n++] = ' ';
            mid[n++] = '-';
            mid[n++] = '>';
            mid[n++] = ' ';
            while (*mp != '\0' && n + 1 < sizeof(mid))
                mid[n++] = *mp++;
            {
                uint32_t maxc = (x0 + w - mx) / g_cw;

                if (n > maxc)
                    n = maxc;
            }
            cw_text(mx, y0 + (uint32_t)(k + 1) * g_ch, FM_DIM, mid, n);
        }
    }
    /* 余下空行铺底色（滚动后不足一屏） */
    for (; k + 1 < vis; k++)
        cw_fill(x0, y0 + (uint32_t)(k + 1) * g_ch, w, g_ch, FM_BG);
    return 0;
}

int draw_status_row(void)
{
    cw_panel_t p;
    uint32_t y = (g_rows - 1) * g_ch;
    char buf[128];
    unsigned long n = 0;
    long total = fm_row_count();

    cw_panel_init(&p, 0, y, g_ww, g_ch, (uint8_t)g_cw);
    p.base = FM_TOOL_BG;
    p.border = 0x00111118u;
    p.surround = FM_BG;
    cw_panel_paint(&p);
    if (g_status[0] != '\0')
    {
        while (g_status[n] != '\0' && n + 1 < sizeof(buf))
        {
            buf[n] = g_status[n];
            n++;
        }
    }
    else
    {
        char rev[20];
        int ni = 0;
        long v = total;

        if (v == 0)
            rev[ni++] = '0';
        while (v > 0)
        {
            rev[ni++] = (char)('0' + v % 10);
            v /= 10;
        }
        while (ni > 0)
            buf[n++] = rev[--ni];
        {
            const char *t = " item(s)";

            while (*t != '\0' && n + 1 < sizeof(buf))
                buf[n++] = *t++;
        }
    }
    /* 右端：选中项名 */
    if (g_sel >= 0 && g_sel < fm_row_count() && g_cols > 24)
    {
        const char *s =
            g_is_root ? g_parts[g_sel].name : g_ents[g_sel].name;
        unsigned long sn = strlen(s);
        uint32_t maxc = (g_ww - n * g_cw) / g_cw;

        if (sn > 40)
            sn = 40;
        if ((unsigned long)maxc > sn + 4 && sn > 0)
            cw_text(g_ww - (sn + 4) * g_cw, y, FM_DIM, s, sn);
    }
    cw_text(4, y, FM_DIM, buf, n);
    return 0;
}

int full_redraw(void)
{
    uint32_t sc = side_cols();
    uint32_t mid_y;
    uint32_t mid_h;

    if (send_fill(0, 0, g_ww, g_wh, FM_BG) != 0)
        return -1;
    g_side_w = sc * g_cw;
    if (draw_toolbar() != 0)
        return -1;
    mid_y = g_ch;
    mid_h = (g_rows - 2) * g_ch;
    if (mid_h < g_ch)
        return draw_status_row();
    if (g_side_w != 0)
    {
        if (draw_sidebar(mid_y, mid_h) != 0)
            return -1;
        if (draw_content(g_side_w, mid_y, g_ww - g_side_w, mid_h) != 0)
            return -1;
    }
    else
    {
        if (draw_content(0, mid_y, g_ww, mid_h) != 0)
            return -1;
    }
    return draw_status_row();
}
