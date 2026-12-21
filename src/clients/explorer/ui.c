#include "explorer.h"
#include <stdio.h>


int g_lang;

/* 每项：{English, 简体中文}，索引与 explorer.h 的 EXSTR_* 对应 */
static const char *const g_explorer_i18n[][2] = {
    {"This PC", "此电脑"},
    {"Name", "名称"},
    {"Size", "大小"},
    {" item(s)", " 个项目"},
    {"mkdir", "新建"},
    {"rename", "重命名"},
    {"rmdir", "删除目录"},
    {"rm", "删除"},
    {"mkdir: ", "新建目录: "},
    {"rename: ", "重命名: "},
    {"delete ", "删除 "},
    {"? Enter=yes Esc=no", "? Enter=确定 Esc=取消"},
    {"mkdir: name too long", "新建目录: 名称过长"},
    {"rename: name too long", "重命名: 名称过长"},
    {"created", "已创建"},
    {"renamed", "已重命名"},
    {"deleted", "已删除"},
    {"select an item first", "请先选择一个项目"},
    {"not mounted", "未挂载"},
    {"cannot list dir", "无法读取目录"},
    {"not a dir", "不是目录"},
    {"no parts", "没有分区"},
    {" exists", " 已存在"},
    {" not found", " 不存在"},
    {" dir not empty", " 目录非空"},
    {" is a dir", " 是目录"},
    {" read-only fs", " 只读文件系统"},
    {" disk full", " 磁盘已满"},
    {" in use", " 正在使用"},
    {" failed", " 失败"},
};

const char *explorer_tr(int id)
{
    if (id < 0 || id >= EXSTR_COUNT)
        return "";
    return g_explorer_i18n[id][g_lang ? 1 : 0];
}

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
uint32_t g_seg_x0[EXPLORER_MAX_SEGS];
uint32_t g_seg_x1[EXPLORER_MAX_SEGS];
unsigned long g_seg_len[EXPLORER_MAX_SEGS];
int g_side_rows = 0;

/* UTF-8 单字解码（explorer 显示用；失败回 '?'，耗 1 字节） */
static unsigned long explorer_one(const char *s, unsigned long left,
                            uint32_t *cp_out)
{
    unsigned char b0;
    uint32_t cp;
    unsigned long need;
    unsigned long k;

    if (s == NULL || left == 0 || cp_out == NULL)
        return 1;
    b0 = (unsigned char)s[0];
    if (b0 < 0x80)
    {
        *cp_out = b0;
        return 1;
    }
    if ((b0 & 0xE0) == 0xC0)
    {
        cp = b0 & 0x1F;
        need = 2;
    }
    else if ((b0 & 0xF0) == 0xE0)
    {
        cp = b0 & 0x0F;
        need = 3;
    }
    else if ((b0 & 0xF8) == 0xF0)
    {
        cp = b0 & 0x07;
        need = 4;
    }
    else
    {
        *cp_out = '?';
        return 1;
    }
    if (need > left)
    {
        *cp_out = '?';
        return 1;
    }
    for (k = 1; k < need; k++)
    {
        if (((unsigned char)s[k] & 0xC0) != 0x80)
        {
            *cp_out = '?';
            return 1;
        }
        cp = (cp << 6) | ((unsigned char)s[k] & 0x3F);
    }
    *cp_out = cp;
    return need;
}

static uint32_t explorer_cells(uint32_t cp)
{
    return cp < 0x80 ? 1 : 2;
}

static uint32_t explorer_disp_cells(const char *s, unsigned long n)
{
    unsigned long i = 0;
    uint32_t c = 0;

    if (s == NULL)
        return 0;
    while (i < n && s[i] != '\0')
    {
        uint32_t cp;
        unsigned long nb = explorer_one(s + i, n - i, &cp);

        c += explorer_cells(cp);
        i += nb;
    }
    return c;
}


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


static int draw_toolbar(void)
{
    cw_panel_t p;
    uint32_t bh = g_ch - 4;
    uint32_t by = 2;
    uint32_t x;

    cw_panel_init(&p, 0, 0, g_ww, g_ch, (uint8_t)g_cw);
    p.base = EXPLORER_TOOL_BG;
    p.hi = 0x002F2F2Fu;
    p.border = 0x003A3A3Au;
    p.surround = EXPLORER_BG;
    p.round = CW_PANEL_SQUARE;
    cw_panel_paint(&p);

    g_btn_w = 2 * g_cw;
    x = 4;
    g_btn_back_x0 = x;
    cw_fill(x, by, g_btn_w, bh, 0x00303030u);
    cw_text(x + (g_btn_w - g_cw) / 2, 0, EXPLORER_FG, "<", 1);
    x += g_btn_w + 2;
    g_btn_root_x0 = x;
    cw_fill(x, by, g_btn_w, bh, 0x00303030u);
    cw_text(x + (g_btn_w - g_cw) / 2, 0, EXPLORER_FG, "^", 1);
    x += g_btn_w + 2 + 4;

    g_nsegs = 0;
    if (g_nsegs < EXPLORER_MAX_SEGS)
    {
        const char *t = explorer_tr(EXSTR_THIS_PC);
        unsigned long n = 0;

        while (t[n] != '\0')
            n++;
        g_seg_x0[0] = x;
        g_seg_x1[0] = x + explorer_disp_cells(t, n) * g_cw;
        g_seg_len[0] = 0;
        cw_text(x, 0, g_is_root ? 0x00FFFFFFu : EXPLORER_DIM, t, n);
        x = g_seg_x1[0];
        g_nsegs = 1;
    }
    if (!g_is_root)
    {
        unsigned long plen = strlen(g_path);
        unsigned long start = 0;
        char seg[EXPLORER_PATH_MAX];

        while (g_nsegs < EXPLORER_MAX_SEGS && start < plen)
        {
            unsigned long end;
            unsigned long n = 0;

            end = start + 1;
            while (end < plen && g_path[end] != '/')
                end++;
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
            cw_text(x, 0, EXPLORER_DIM, " > ", 3);
            x += 3 * g_cw;
            g_seg_x0[g_nsegs] = x;
            cw_text(x, 0, end == plen ? 0x00FFFFFFu : EXPLORER_DIM, seg, n);
            x += explorer_disp_cells(seg, n) * g_cw;
            g_seg_x1[g_nsegs] = x;
            g_seg_len[g_nsegs] = end;
            g_nsegs++;
            start = end;
        }
    }
    return 0;
}


/* 侧栏：复用通用 cw_sidebar 组件。项 = This PC + 已挂载分区（未挂载的
   分区只出现在右侧根视图，不进侧栏；与旧手写版条目顺序一致）。 */
static const char *s_sb_items[1 + EXPLORER_MAX_PARTS];
static uint8_t s_sb_icons[1 + EXPLORER_MAX_PARTS];
static long g_side_cols = -1; /* 分隔条拖动后的侧栏列数；<0=自动 */

static void layout_sidebar(cw_sidebar_t *sb, uint32_t y0, uint32_t hgt)
{
    uint32_t sc = side_cols();
    uint32_t req;
    uint32_t side_w;
    unsigned long n = 0;
    long i;
    long sel;

    s_sb_items[0] = explorer_tr(EXSTR_THIS_PC);
    s_sb_icons[0] = CW_ICON_PC;
    n = 1;
    for (i = 0; i < g_nparts &&
         n < sizeof(s_sb_items) / sizeof(s_sb_items[0]);
         i++)
    {
        if (g_parts[i].mountpoint[0] == '\0')
            continue;
        s_sb_items[n] = g_parts[i].mountpoint;
        s_sb_icons[n] = CW_ICON_DISK;
        n++;
    }
    if (g_is_root)
    {
        sel = 0;
    }
    else
    {
        /* 当前路径归属哪个挂载点 → 该行选中；取最长前缀（最具体） */
        unsigned long best = 0;
        unsigned long bestml = 0;
        unsigned long k;

        sel = -1;
        for (k = 1; k < n; k++)
        {
            unsigned long ml = strlen(s_sb_items[k]);
            unsigned long j;

            if (strlen(g_path) < ml)
                continue;
            for (j = 0; j < ml; j++)
            {
                if (g_path[j] != s_sb_items[k][j])
                    break;
            }
            if (j == ml && ml > bestml)
            {
                bestml = ml;
                best = k;
            }
        }
        if (bestml > 0)
            sel = (long)best;
    }
    if (sc == 0)
    {
        /* 窄窗口：无侧栏（拖动宽度在此不生效） */
        side_w = 0;
    }
    else
    {
        req = g_side_cols >= 0 ? (uint32_t)g_side_cols : sc;
        if (req < 8)
            req = 8;
        side_w = req * g_cw;
        while (side_w + 16 * g_cw > g_ww && side_w > 8 * g_cw)
            side_w -= g_cw;
    }
    cw_sidebar_init(sb, 0, y0, g_ww, hgt, side_w, (uint8_t)g_cw,
                    (uint8_t)g_ch);
    sb->items = s_sb_items;
    sb->icons = s_sb_icons;
    sb->nitems = n;
    sb->sel = sel;
    sb->hover = -1;
    sb->side_bg = EXPLORER_SIDE_BG;
    sb->divider = EXPLORER_SIDE_BORDER;
    sb->fg = EXPLORER_FG;
    sb->fg_sel = 0x00FFFFFFu;
    sb->base_sel = EXPLORER_SEL_BG;
    sb->base_hover = EXPLORER_HOVER_BG;
    sb->icon_c1 = EXPLORER_DISK_ICON;
    sb->icon_c2 = EXPLORER_DISK_ICON2;
    g_side_w = sb->side_w;
    g_side_rows = (int)n;
}

long explorer_sidebar_hit(uint32_t x, uint32_t y)
{
    cw_sidebar_t sb;
    uint32_t mid_h;
    long idx;
    uint32_t rows;

    if (g_rows < 3)
        return -2;
    mid_h = (g_rows - 2) * g_ch;
    layout_sidebar(&sb, g_ch, mid_h);
    idx = cw_sidebar_hit(&sb, x, y);
    if (idx < 0)
        return idx;
    /* 组件只按 nitems 判定；超出可视高度的行没画出来，不响应 */
    rows = sb.cell_h != 0 ? sb.h / sb.cell_h : 0;
    if (idx >= (long)rows)
        return -1;
    return idx;
}

int explorer_div_hit(uint32_t x, uint32_t y)
{
    cw_sidebar_t sb;
    uint32_t mid_h;

    if (g_rows < 3)
        return 0;
    mid_h = (g_rows - 2) * g_ch;
    layout_sidebar(&sb, g_ch, mid_h);
    return cw_sidebar_div_hit(&sb, x, y, g_cw);
}

/* 拖动分隔条：x 为窗口内横坐标；按列吸附，变化才回 1（需重绘） */
int explorer_drag_to(uint32_t x)
{
    long cols = (long)((x + g_cw / 2) / g_cw);
    long lo = 8;
    long hi = (long)g_cols - 16;

    if (hi < lo)
        hi = lo;
    if (cols < lo)
        cols = lo;
    if (cols > hi)
        cols = hi;
    if (cols == g_side_cols)
        return 0;
    g_side_cols = cols;
    return 1;
}


static int draw_content(uint32_t x0, uint32_t y0, uint32_t w, uint32_t hgt)
{
    cw_panel_t p;
    long vis = hgt / (long)g_ch;
    long d;
    long k;

    cw_panel_init(&p, x0, y0, w, hgt, (uint8_t)g_cw);
    p.base = EXPLORER_BG;
    p.surround = EXPLORER_BG;
    cw_panel_paint(&p);
    if (vis <= 0)
        return 0;

    {
        cw_row_t r;
        const char *hn = explorer_tr(EXSTR_NAME);
        const char *hs = explorer_tr(EXSTR_SIZE);

        cw_row_init(&r, x0, y0, w, g_ch, (uint8_t)g_cw, (uint8_t)g_ch);
        r.text = hn;
        r.sub = hs;
        r.fg = EXPLORER_DIM;
        r.icon_bg = EXPLORER_BG;
        r.muted = 1;
        cw_row_paint(&r);
        cw_fill(x0, y0 + g_ch - 1, w, 1, EXPLORER_SIDE_BORDER);
    }
    for (k = 0, d = g_top; k + 1 < vis && d < explorer_row_count(); k++, d++)
    {
        cw_row_t r;
        char sz[24];
        unsigned long sn = 0;

        cw_row_init(&r, x0, y0 + (uint32_t)(k + 1) * g_ch, w, g_ch,
                    (uint8_t)g_cw, (uint8_t)g_ch);
        r.icon_bg = EXPLORER_BG;
        if (g_is_root)
        {
            csos_part_t *pt = &g_parts[d];

            r.icon = CW_ICON_DISK;
            r.icon_c1 = EXPLORER_DISK_ICON;
            r.icon_c2 = EXPLORER_DISK_ICON2;
            r.text = pt->name;
            r.fg = pt->mountpoint[0] != '\0' ? EXPLORER_FG : EXPLORER_DIM;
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
                r.icon_c1 = EXPLORER_DIR_ICON;
                r.icon_c2 = EXPLORER_DIR_ICON2;
                r.text = e->name;
                r.fg = EXPLORER_DIR_FG;
            }
            else
            {
                r.icon = CW_ICON_FILE;
                r.icon_c1 = EXPLORER_FILE_ICON;
                r.icon_c2 = EXPLORER_FILE_ICON2;
                r.text = e->name;
                r.fg = EXPLORER_FG;
                sn = fmt_size(e->size, sz);
                sz[sn] = '\0';
                r.sub = sz;
            }
        }
        r.state = d == g_sel ? CW_ROW_SELECTED : CW_ROW_IDLE;
        cw_row_paint(&r);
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
                unsigned long bi = 0;
                uint32_t cc = 0;

                /* 按显示列截断，永不拆 UTF-8 序列 */
                while (bi < n)
                {
                    uint32_t cp;
                    unsigned long nb = explorer_one(mid + bi, n - bi, &cp);
                    uint32_t wone = explorer_cells(cp);

                    if (cc + wone > maxc)
                        break;
                    cc += wone;
                    bi += nb;
                }
                n = bi;
            }
            cw_text(mx, y0 + (uint32_t)(k + 1) * g_ch, EXPLORER_DIM, mid, n);
        }
    }
    for (; k + 1 < vis; k++)
        cw_fill(x0, y0 + (uint32_t)(k + 1) * g_ch, w, g_ch, EXPLORER_BG);
    return 0;
}

int draw_status_row(void)
{
    cw_panel_t p;
    uint32_t y = (g_rows - 1) * g_ch;
    char buf[128];
    unsigned long n = 0;
    long total = explorer_row_count();

    cw_panel_init(&p, 0, y, g_ww, g_ch, (uint8_t)g_cw);
    p.base = EXPLORER_TOOL_BG;
    p.border = 0x003A3A3Au;
    p.surround = EXPLORER_BG;
    cw_panel_paint(&p);
    if (g_prompt_kind != EXPLORER_PROMPT_NONE)
    {
        /* 模态输入行：前缀 + 编辑缓冲 + 光标；删除项只认 Enter/Esc */
        const char *pre = explorer_tr(EXSTR_PROMPT_MKDIR);
        const char *suffix = "_";
        unsigned long i;

        if (g_prompt_kind == EXPLORER_PROMPT_RENAME)
            pre = explorer_tr(EXSTR_PROMPT_RENAME);
        else if (g_prompt_kind == EXPLORER_PROMPT_DELETE)
        {
            pre = explorer_tr(EXSTR_PROMPT_DELETE_PREFIX);
            suffix = explorer_tr(EXSTR_PROMPT_DELETE_SUFFIX);
        }
        for (i = 0; pre[i] != '\0' && n + 1 < sizeof(buf); i++)
            buf[n++] = pre[i];
        if (g_prompt_kind == EXPLORER_PROMPT_DELETE)
        {
            if (g_sel >= 0 && g_sel < g_nents)
            {
                const char *nm = g_ents[g_sel].name;

                for (i = 0; nm[i] != '\0' && n + 1 < sizeof(buf); i++)
                    buf[n++] = nm[i];
            }
        }
        else
        {
            for (i = 0; i < g_prompt_len && n + 1 < sizeof(buf); i++)
                buf[n++] = g_prompt_buf[i];
        }
        for (i = 0; suffix[i] != '\0' && n + 1 < sizeof(buf); i++)
            buf[n++] = suffix[i];
        cw_text(4, y, EXPLORER_FG, buf, n);
        return 0;
    }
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
            const char *t = explorer_tr(EXSTR_ITEMS);

            while (*t != '\0' && n + 1 < sizeof(buf))
                buf[n++] = *t++;
        }
    }
    if (g_sel >= 0 && g_sel < explorer_row_count() && g_cols > 24)
    {
        const char *s =
            g_is_root ? g_parts[g_sel].name : g_ents[g_sel].name;
        unsigned long sn = strlen(s);
        uint32_t maxc = (g_ww - explorer_disp_cells(buf, n) * g_cw) / g_cw;
        unsigned long bi = 0;
        uint32_t cc = 0;

        /* 最多 40 列显示宽，且不拆 UTF-8 序列 */
        while (bi < sn && cc < 40)
        {
            uint32_t cp;
            unsigned long nb = explorer_one(s + bi, sn - bi, &cp);
            uint32_t wone = explorer_cells(cp);

            if (cc + wone > 40)
                break;
            cc += wone;
            bi += nb;
        }
        sn = bi;
        if ((unsigned long)maxc > cc + 4 && sn > 0)
            cw_text(g_ww - (cc + 4) * g_cw, y, EXPLORER_DIM, s, sn);
    }
    cw_text(4, y, EXPLORER_DIM, buf, n);
    return 0;
}

int full_redraw(void)
{
    cw_sidebar_t sb;
    uint32_t mid_y;
    uint32_t mid_h;
    int rc = 0;

    if (comp_begin_frame(g_cmdfd) != 0)
        return -1;
    if (send_fill(0, 0, g_ww, g_wh, EXPLORER_BG) != 0)
    {
        rc = -1;
        goto done;
    }
    if (draw_toolbar() != 0)
    {
        rc = -1;
        goto done;
    }
    mid_y = g_ch;
    mid_h = (g_rows - 2) * g_ch;
    if (mid_h < g_ch)
    {
        rc = draw_status_row();
        goto done;
    }
    layout_sidebar(&sb, mid_y, mid_h);
    if (sb.side_w != 0)
    {
        cw_sidebar_paint(&sb);
        if (draw_content(sb.pane_x, mid_y, sb.pane_w, mid_h) != 0)
        {
            rc = -1;
            goto done;
        }
    }
    else
    {
        if (draw_content(0, mid_y, g_ww, mid_h) != 0)
        {
            rc = -1;
            goto done;
        }
    }
    rc = draw_status_row();
done:
    if (rc == 0 && comp_end_frame(g_cmdfd) != 0)
        rc = -1;
    return rc;
}
