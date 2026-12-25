#include "comp.h"
#include "menu.h"
#include "i18n.h"
#include "tfont.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* ---- 视觉参数（逻辑像素，渲染时乘 g_compositor.renderer.scale） ---- */
#define MENU_MAX_DEPTH 4
#define MENU_RADIUS 8u
#define MENU_SHADOW_PAD 14u
#define MENU_SHADOW_OFF 4u
#define MENU_PAD_Y 4u
#define MENU_ITEM_H 32u
#define MENU_SEP_H 9u
#define MENU_ITEM_INSET 4u
#define MENU_CONTENT_X 12u
#define MENU_ICON_SIZE 16u
#define MENU_ICON_GAP 12u
#define MENU_RIGHT_PAD 12u
#define MENU_ARROW_W 16u
#define MENU_ARROW_GAP 4u

#define MENU_BG 0x002C2C2Cu
#define MENU_BORDER 0x003F3F3Fu
#define MENU_FG 0x00F3F3F3u
#define MENU_FG_DISABLED 0x008A8A8Au
#define MENU_HOVER 0x003A3A3Au
#define MENU_PRESSED 0x00323232u
#define MENU_SEP 0x00424242u
#define MENU_ICON_FG 0x00E6E6E6u
#define MENU_ARROW_FG 0x00C8C8C8u

typedef struct menu_level
{
    const cs_menu_t *def;
    comp_rect_t rect; /* 面板矩形（屏坐标，不含阴影） */
    int hover;        /* 悬停项序号，-1 为无 */
    int from_index;   /* 父菜单项序号 */
    uint32_t has_icon;
    uint32_t has_arrow;
} menu_level_t;

typedef struct menu_state
{
    int open;
    int depth;
    uint32_t user;
    int press_level;
    int press_item;
    menu_level_t levels[MENU_MAX_DEPTH];
} menu_state_t;

/* 菜单层：预乘 alpha 的 ARGB 像素，仅状态变化时重建，present 时叠加到前台 */
typedef struct menu_layer
{
    uint32_t *px;
    uint32_t x;
    uint32_t y;
    uint32_t w;
    uint32_t h;
    int valid;
} menu_layer_t;

static menu_state_t g_menu;
static menu_layer_t g_layer;
static uint32_t *g_layer_px;
static size_t g_layer_cap;

static int mscale(void)
{
    return g_compositor.renderer.scale < 1 ? 1 : (int)g_compositor.renderer.scale;
}

/* ---- 16x16 单色图标位图 ---- */
static const char g_icon_view[] =
    "................"
    ".######..######."
    ".######..######."
    ".######..######."
    ".######..######."
    ".######..######."
    ".######..######."
    "................"
    ".######..######."
    ".######..######."
    ".######..######."
    ".######..######."
    ".######..######."
    ".######..######."
    "................"
    "................";

static const char g_icon_sort[] =
    ".......##......."
    "......####......"
    ".....######....."
    "....###..###...."
    "...###....###..."
    ".......##......."
    ".......##......."
    ".......##......."
    ".......##......."
    ".......##......."
    "...###....###..."
    "....###..###...."
    ".....######....."
    "......####......"
    ".......##......."
    "................";

static const char g_icon_refresh[] =
    "................"
    "......####...##."
    "....###..###.###"
    "...##......#####"
    "..##........###."
    "..##........##.."
    "..##............"
    "..##............"
    "..##........##.."
    "..##........##.."
    "...##......##..."
    "....###..###...."
    "......####......"
    "................"
    "................"
    "................";

static const char g_icon_new[] =
    "................"
    ".......##......."
    ".......##......."
    ".......##......."
    ".......##......."
    ".......##......."
    ".##############."
    ".##############."
    ".......##......."
    ".......##......."
    ".......##......."
    ".......##......."
    ".......##......."
    ".......##......."
    "................"
    "................";

static const char g_icon_display[] =
    "................"
    "################"
    "#..............#"
    "#..............#"
    "#..............#"
    "#..............#"
    "#..............#"
    "#..............#"
    "#..............#"
    "################"
    ".......##......."
    ".......##......."
    ".......##......."
    "....########...."
    "...##########..."
    "................";

static const char g_icon_personalize[] =
    "................"
    ".............##."
    "............###."
    "...........###.."
    "..........###..."
    ".........###...."
    "........###....."
    ".......###......"
    "......###......."
    ".....###........"
    "....###........."
    "...####........."
    "..######........"
    "..#####........."
    "...###.........."
    "................";

static const char g_icon_folder[] =
    "................"
    "................"
    "..####.........."
    ".######........."
    ".########......."
    ".##############."
    ".##############."
    ".##############."
    ".##############."
    ".##############."
    ".##############."
    ".##############."
    ".##############."
    "................"
    "................"
    "................";

static const char g_icon_shortcut[] =
    "................"
    "...###########.."
    "...###########.."
    "...##.......##.."
    "...##.......##.."
    "...##...##..##.."
    "...##...###.##.."
    "...##...######.."
    "...##...#####..."
    "...##.......##.."
    "...##.......##.."
    "...###########.."
    "...###########.."
    "................"
    "................"
    "................";

static const char g_icon_document[] =
    "................"
    "...#########...."
    "...##.....###..."
    "...##......###.."
    "...##.......##.."
    "...##.......##.."
    "...##.......##.."
    "...##.......##.."
    "...##.......##.."
    "...##.......##.."
    "...##.......##.."
    "...##.......##.."
    "...##.......##.."
    "...###########.."
    "................"
    "................";

static const char g_icon_open[] =
    "................"
    "....#######....."
    "....##....##...."
    "....##....##...."
    "....##....##...."
    "....##....##...."
    "....##....##...."
    "....##....##...."
    "....##....##...."
    "....##....##...."
    "....##....##...."
    "...####..####..."
    "................"
    ".......###......"
    "........###....."
    ".........###....";

static const char g_icon_properties[] =
    "................"
    ".....######....."
    "...##########..."
    "..############.."
    "..#####..#####.."
    ".#####....#####."
    ".#####....#####."
    ".##############."
    ".#####..#######."
    ".#####...######."
    ".#####....#####."
    "..#####..#####.."
    "..############.."
    "...##########..."
    ".....######....."
    "................";

static const char g_icon_check[] =
    "................"
    "................"
    ".............##."
    "............###."
    "...........###.."
    "..........###..."
    ".........###...."
    "........###....."
    "..##...###......"
    "..###.###......."
    "...#####........"
    "....###........."
    ".....#.........."
    "................"
    "................"
    "................";

static const char g_icon_chevron[] =
    "................"
    "................"
    "......##........"
    ".......##......."
    "........##......"
    ".........##....."
    "..........##...."
    ".........##....."
    "........##......"
    ".......##......."
    "......##........"
    "................"
    "................"
    "................"
    "................"
    "................";

static const char *menu_icon_bitmap(uint8_t icon)
{
    switch (icon)
    {
    case MENU_ICON_VIEW:
        return g_icon_view;
    case MENU_ICON_SORT:
        return g_icon_sort;
    case MENU_ICON_REFRESH:
        return g_icon_refresh;
    case MENU_ICON_NEW:
        return g_icon_new;
    case MENU_ICON_DISPLAY:
        return g_icon_display;
    case MENU_ICON_PERSONALIZE:
        return g_icon_personalize;
    case MENU_ICON_FOLDER:
        return g_icon_folder;
    case MENU_ICON_SHORTCUT:
        return g_icon_shortcut;
    case MENU_ICON_DOCUMENT:
        return g_icon_document;
    case MENU_ICON_OPEN:
        return g_icon_open;
    case MENU_ICON_PROPERTIES:
        return g_icon_properties;
    default:
        return NULL;
    }
}

/* ---- 预乘 ARGB 图层绘制 ---- */
static void layer_px_blend(menu_layer_t *L, int x, int y, uint32_t color,
                           uint32_t alpha)
{
    uint32_t *p;
    uint32_t sr;
    uint32_t sg;
    uint32_t sb;
    uint32_t inv;
    uint32_t d;
    uint32_t da;
    uint32_t dr;
    uint32_t dg;
    uint32_t db;

    if (x < 0 || y < 0 || (uint32_t)x >= L->w || (uint32_t)y >= L->h)
        return;
    if (alpha == 0)
        return;
    if (alpha > 255)
        alpha = 255;
    sr = ((color >> 16) & 0xFFu) * alpha / 255u;
    sg = ((color >> 8) & 0xFFu) * alpha / 255u;
    sb = (color & 0xFFu) * alpha / 255u;
    p = &L->px[(unsigned long)y * L->w + (uint32_t)x];
    if (alpha == 255)
    {
        *p = 0xFF000000u | (sr << 16) | (sg << 8) | sb;
        return;
    }
    d = *p;
    da = d >> 24;
    if (da == 0)
    {
        *p = (alpha << 24) | (sr << 16) | (sg << 8) | sb;
        return;
    }
    inv = 255u - alpha;
    dr = ((d >> 16) & 0xFFu) * inv / 255u + sr;
    dg = ((d >> 8) & 0xFFu) * inv / 255u + sg;
    db = (d & 0xFFu) * inv / 255u + sb;
    if (dr > 255)
        dr = 255;
    if (dg > 255)
        dg = 255;
    if (db > 255)
        db = 255;
    da = da * inv / 255u + alpha;
    *p = (da << 24) | (dr << 16) | (dg << 8) | db;
}

static int round_corner_bit(int px, int py, int w, int h, int r)
{
    int left = px < r;
    int right = px >= w - r;
    int top = py < r;
    int bottom = py >= h - r;

    if (r == 0 || !(left || right) || !(top || bottom))
        return 0;
    if (top && left)
        return COMP_ROUND_TL;
    if (top && right)
        return COMP_ROUND_TR;
    if (bottom && left)
        return COMP_ROUND_BL;
    return COMP_ROUND_BR;
}

static int round_corner_center(int bit, int w, int h, int r, int *cx, int *cy)
{
    if (bit == COMP_ROUND_TL)
    {
        *cx = r;
        *cy = r;
    }
    else if (bit == COMP_ROUND_TR)
    {
        *cx = w - r;
        *cy = r;
    }
    else if (bit == COMP_ROUND_BL)
    {
        *cx = r;
        *cy = h - r;
    }
    else if (bit == COMP_ROUND_BR)
    {
        *cx = w - r;
        *cy = h - r;
    }
    else
    {
        return 0;
    }
    return 1;
}

/* 4x4 超采样覆盖率（0..16） */
static uint32_t round_corner_cov(int px, int py, int w, int h, int r, int bit)
{
    int cx = 0;
    int cy = 0;
    int64_t rr = (int64_t)8 * r;
    int sx;
    int sy;
    uint32_t cov = 0;

    if (!round_corner_center(bit, w, h, r, &cx, &cy))
        return 16;
    for (sy = 0; sy < 4; sy++)
    {
        for (sx = 0; sx < 4; sx++)
        {
            int64_t fx = (int64_t)px * 8 + 2 * sx + 1;
            int64_t fy = (int64_t)py * 8 + 2 * sy + 1;
            int64_t dx = fx - (int64_t)cx * 8;
            int64_t dy = fy - (int64_t)cy * 8;

            if (dx * dx + dy * dy <= rr * rr)
                cov++;
        }
    }
    return cov;
}

static void layer_fill_round(menu_layer_t *L, int x, int y, int w, int h,
                             uint32_t radius, uint32_t color, uint32_t alpha)
{
    int r = (int)radius;
    int lx0 = x - (int)L->x;
    int ly0 = y - (int)L->y;
    int lx1 = lx0 + w;
    int ly1 = ly0 + h;
    int cx0;
    int cy0;
    int cx1;
    int cy1;
    int i;
    int j;

    if (w <= 0 || h <= 0)
        return;
    if (r < 0)
        r = 0;
    if ((uint64_t)r * 2u > (uint32_t)w)
        r = w / 2;
    if ((uint64_t)r * 2u > (uint32_t)h)
        r = h / 2;
    cx0 = lx0 < 0 ? 0 : lx0;
    cy0 = ly0 < 0 ? 0 : ly0;
    cx1 = lx1 > (int)L->w ? (int)L->w : lx1;
    cy1 = ly1 > (int)L->h ? (int)L->h : ly1;
    for (j = cy0; j < cy1; j++)
    {
        for (i = cx0; i < cx1; i++)
        {
            int rx = i - lx0;
            int ry = j - ly0;
            int bit = round_corner_bit(rx, ry, w, h, r);
            uint32_t cov = 16;

            if (bit != 0)
                cov = round_corner_cov(rx, ry, w, h, r, bit);
            if (cov == 0)
                continue;
            layer_px_blend(L, i, j, color, alpha * cov / 16u);
        }
    }
}

static void layer_fill_rect(menu_layer_t *L, int x, int y, int w, int h,
                            uint32_t color, uint32_t alpha)
{
    layer_fill_round(L, x, y, w, h, 0, color, alpha);
}

static void layer_icon_mask(menu_layer_t *L, int x, int y, const char *bmp,
                            uint32_t fg)
{
    int s = mscale();
    int r;
    int c;

    if (bmp == NULL)
        return;
    for (r = 0; r < 16; r++)
    {
        for (c = 0; c < 16; c++)
        {
            if (bmp[r * 16 + c] == '#')
                layer_fill_rect(L, x + c * s, y + r * s, s, s, fg, 255);
        }
    }
}

static void layer_text(menu_layer_t *L, int x, int y, const char *s, uint32_t fg)
{
    const uint8_t *p = (const uint8_t *)s;
    unsigned long len = 0;
    unsigned long i = 0;
    uint32_t dx = 0;
    uint32_t ch = COMP_FONT_H * (uint32_t)mscale();

    if (p == NULL)
        return;
    while (p[len] != '\0')
        len++;
    while (i < len)
    {
        uint32_t cp;
        unsigned long nb;
        int cells = 1;
        const uint8_t *a;

        if (tfont_utf8(p + i, len - i, &cp, &nb) != 0)
        {
            cp = '?';
            nb = 1;
        }
        a = tfont_glyph_cp(cp, g_compositor.renderer.scale, &cells);
        if (a == NULL)
        {
            log_failure("FONT", "glyph U+%x unavailable, halting\n", cp);
            g_compositor.fatal(&g_compositor, "font: glyph unavailable");
        }
        if (cells < 1)
            cells = 1;
        if (cells > 2)
            cells = 2;
        {
            uint32_t cw = (uint32_t)cells * COMP_FONT_W * g_compositor.renderer.scale;
            uint32_t r;
            uint32_t c;

            for (r = 0; r < ch; r++)
            {
                int ly = y - (int)L->y + (int)r;

                if (ly < 0 || (uint32_t)ly >= L->h)
                    continue;
                for (c = 0; c < cw; c++)
                {
                    uint32_t av = a[(unsigned long)r * cw + c];
                    int lx = x - (int)L->x + (int)dx + (int)c;

                    if (av == 0 || lx < 0 || (uint32_t)lx >= L->w)
                        continue;
                    layer_px_blend(L, lx, ly, fg, av);
                }
            }
            dx += cw;
        }
        i += nb;
    }
}

/* ---- 菜单数据 ---- */
static const cs_menu_item_t g_view_items[] = {
    {STR_VIEW_LARGE_ICONS, MENU_ICON_NONE, 0, MENU_CMD_VIEW_LARGE, NULL},
    {STR_VIEW_MEDIUM_ICONS, MENU_ICON_NONE, MENU_ITEM_CHECKED,
     MENU_CMD_VIEW_MEDIUM, NULL},
    {STR_VIEW_SMALL_ICONS, MENU_ICON_NONE, 0, MENU_CMD_VIEW_SMALL, NULL},
    {STR_NONE, MENU_ICON_NONE, MENU_ITEM_SEP, 0, NULL},
    {STR_VIEW_AUTO_ARRANGE, MENU_ICON_NONE, 0, MENU_CMD_VIEW_AUTO_ARRANGE,
     NULL},
    {STR_VIEW_ALIGN_GRID, MENU_ICON_NONE, MENU_ITEM_CHECKED,
     MENU_CMD_VIEW_ALIGN_GRID, NULL},
    {STR_VIEW_SHOW_ICONS, MENU_ICON_NONE, MENU_ITEM_CHECKED,
     MENU_CMD_VIEW_SHOW_ICONS, NULL},
};
static const cs_menu_t g_view_menu = {g_view_items, 7, 0};

static const cs_menu_item_t g_sort_items[] = {
    {STR_SORT_NAME, MENU_ICON_NONE, MENU_ITEM_CHECKED, MENU_CMD_SORT_NAME,
     NULL},
    {STR_SORT_SIZE, MENU_ICON_NONE, 0, MENU_CMD_SORT_SIZE, NULL},
    {STR_SORT_TYPE, MENU_ICON_NONE, 0, MENU_CMD_SORT_TYPE, NULL},
    {STR_SORT_DATE, MENU_ICON_NONE, 0, MENU_CMD_SORT_DATE, NULL},
};
static const cs_menu_t g_sort_menu = {g_sort_items, 4, 0};

static const cs_menu_item_t g_new_items[] = {
    {STR_NEW_FOLDER, MENU_ICON_FOLDER, 0, MENU_CMD_NEW_FOLDER, NULL},
    {STR_NEW_SHORTCUT, MENU_ICON_SHORTCUT, 0, MENU_CMD_NEW_SHORTCUT, NULL},
    {STR_NEW_DOCUMENT, MENU_ICON_DOCUMENT, 0, MENU_CMD_NEW_DOCUMENT, NULL},
};
static const cs_menu_t g_new_menu = {g_new_items, 3, 0};

static const cs_menu_item_t g_desktop_items[] = {
    {STR_MENU_VIEW, MENU_ICON_VIEW, 0, MENU_CMD_NONE, &g_view_menu},
    {STR_MENU_SORT_BY, MENU_ICON_SORT, 0, MENU_CMD_NONE, &g_sort_menu},
    {STR_MENU_REFRESH, MENU_ICON_REFRESH, 0, MENU_CMD_REFRESH, NULL},
    {STR_MENU_NEW, MENU_ICON_NEW, 0, MENU_CMD_NONE, &g_new_menu},
    {STR_NONE, MENU_ICON_NONE, MENU_ITEM_SEP, 0, NULL},
    {STR_MENU_DISPLAY_SETTINGS, MENU_ICON_DISPLAY, 0,
     MENU_CMD_DISPLAY_SETTINGS, NULL},
    {STR_MENU_PERSONALIZE, MENU_ICON_PERSONALIZE, 0, MENU_CMD_PERSONALIZE,
     NULL},
};
static const cs_menu_t g_desktop_menu = {g_desktop_items, 7, 224};

static const cs_menu_item_t g_icon_app_items[] = {
    {STR_MENU_OPEN, MENU_ICON_OPEN, 0, MENU_CMD_OPEN_ICON, NULL},
    {STR_NONE, MENU_ICON_NONE, MENU_ITEM_SEP, 0, NULL},
    {STR_MENU_PROPERTIES, MENU_ICON_PROPERTIES, 0, MENU_CMD_PROPERTIES, NULL},
};
static const cs_menu_t g_icon_app_menu = {g_icon_app_items, 3, 200};

static const cs_menu_item_t g_icon_file_items[] = {
    {STR_MENU_OPEN, MENU_ICON_OPEN, 0, MENU_CMD_OPEN_ICON, NULL},
    {STR_NONE, MENU_ICON_NONE, MENU_ITEM_SEP, 0, NULL},
    {STR_MENU_RENAME, MENU_ICON_NONE, 0, MENU_CMD_RENAME_ICON, NULL},
    {STR_MENU_DELETE, MENU_ICON_NONE, 0, MENU_CMD_DELETE_ICON, NULL},
    {STR_NONE, MENU_ICON_NONE, MENU_ITEM_SEP, 0, NULL},
    {STR_MENU_PROPERTIES, MENU_ICON_PROPERTIES, 0, MENU_CMD_PROPERTIES, NULL},
};
static const cs_menu_t g_icon_file_menu = {g_icon_file_items, 6, 200};

static const cs_menu_item_t g_taskbar_items[] = {
    {STR_MENU_SHOW_DESKTOP, MENU_ICON_NONE, 0, MENU_CMD_SHOW_DESKTOP, NULL},
    {STR_NONE, MENU_ICON_NONE, MENU_ITEM_SEP, 0, NULL},
    {STR_MENU_TASKBAR_SETTINGS, MENU_ICON_DISPLAY, 0,
     MENU_CMD_TASKBAR_SETTINGS, NULL},
};
static const cs_menu_t g_taskbar_menu = {g_taskbar_items, 3, 220};

static int menu_cmd_checkable(uint16_t cmd)
{
    switch (cmd)
    {
    case MENU_CMD_VIEW_LARGE:
    case MENU_CMD_VIEW_MEDIUM:
    case MENU_CMD_VIEW_SMALL:
    case MENU_CMD_VIEW_AUTO_ARRANGE:
    case MENU_CMD_VIEW_ALIGN_GRID:
    case MENU_CMD_VIEW_SHOW_ICONS:
    case MENU_CMD_SORT_NAME:
    case MENU_CMD_SORT_SIZE:
    case MENU_CMD_SORT_TYPE:
    case MENU_CMD_SORT_DATE:
        return 1;
    default:
        return 0;
    }
}

static int menu_cmd_checked(uint16_t cmd)
{
    switch (cmd)
    {
    case MENU_CMD_VIEW_LARGE:
        return g_compositor.desktop.get_icon_size(&g_compositor.desktop) == DESK_SIZE_LARGE;
    case MENU_CMD_VIEW_MEDIUM:
        return g_compositor.desktop.get_icon_size(&g_compositor.desktop) == DESK_SIZE_MEDIUM;
    case MENU_CMD_VIEW_SMALL:
        return g_compositor.desktop.get_icon_size(&g_compositor.desktop) == DESK_SIZE_SMALL;
    case MENU_CMD_VIEW_AUTO_ARRANGE:
        return g_compositor.desktop.get_auto_arrange(&g_compositor.desktop);
    case MENU_CMD_VIEW_ALIGN_GRID:
        return g_compositor.desktop.get_align_grid(&g_compositor.desktop);
    case MENU_CMD_VIEW_SHOW_ICONS:
        return g_compositor.desktop.get_show_icons(&g_compositor.desktop);
    case MENU_CMD_SORT_NAME:
        return g_compositor.desktop.get_sort(&g_compositor.desktop) == DESK_SORT_NAME;
    case MENU_CMD_SORT_SIZE:
        return g_compositor.desktop.get_sort(&g_compositor.desktop) == DESK_SORT_SIZE;
    case MENU_CMD_SORT_TYPE:
        return g_compositor.desktop.get_sort(&g_compositor.desktop) == DESK_SORT_TYPE;
    case MENU_CMD_SORT_DATE:
        return g_compositor.desktop.get_sort(&g_compositor.desktop) == DESK_SORT_DATE;
    default:
        return 0;
    }
}

/* ---- 布局与测量 ---- */
static uint32_t menu_text_width(const char *s)
{
    unsigned long n = 0;

    if (s == NULL)
        return 0;
    while (s[n] != '\0')
        n++;
    return g_compositor.renderer.text_width(&g_compositor.renderer, s, n);
}

static void menu_measure(const cs_menu_t *def, uint32_t *out_w,
                         uint32_t *out_h, int *out_icon, int *out_arrow)
{
    int s = mscale();
    uint32_t w = def->min_w != 0 ? (uint32_t)def->min_w * (uint32_t)s : 0;
    uint32_t h = 2u * MENU_PAD_Y * (uint32_t)s;
    uint32_t prefix;
    int has_icon = 0;
    int has_arrow = 0;
    int i;

    for (i = 0; i < def->count; i++)
    {
        const cs_menu_item_t *it = &def->items[i];

        if (it->flags & MENU_ITEM_SEP)
        {
            h += MENU_SEP_H * (uint32_t)s;
            continue;
        }
        h += MENU_ITEM_H * (uint32_t)s;
        if (it->icon != MENU_ICON_NONE || menu_cmd_checkable(it->cmd))
            has_icon = 1;
        if (it->submenu != NULL)
            has_arrow = 1;
    }
    prefix = MENU_CONTENT_X * (uint32_t)s;
    if (has_icon)
        prefix += (MENU_ICON_SIZE + MENU_ICON_GAP) * (uint32_t)s;
    for (i = 0; i < def->count; i++)
    {
        const cs_menu_item_t *it = &def->items[i];
        uint32_t row_w;

        if (it->flags & MENU_ITEM_SEP)
            continue;
        row_w = prefix + menu_text_width(comp_tr(it->label)) +
                MENU_RIGHT_PAD * (uint32_t)s;
        if (it->submenu != NULL)
            row_w += (MENU_ARROW_GAP + MENU_ARROW_W) * (uint32_t)s;
        if (row_w > w)
            w = row_w;
    }
    *out_w = w;
    *out_h = h;
    *out_icon = has_icon;
    *out_arrow = has_arrow;
}

static uint32_t menu_work_h(void)
{
    uint32_t bh = g_compositor.taskbar.height(&g_compositor.taskbar);

    return g_compositor.renderer.height > bh ? g_compositor.renderer.height - bh : g_compositor.renderer.height;
}

static int menu_item_y(const menu_level_t *lv, int idx)
{
    int s = mscale();
    int y = (int)lv->rect.y + (int)(MENU_PAD_Y * (uint32_t)s);
    int i;

    for (i = 0; i < idx && i < lv->def->count; i++)
    {
        if (lv->def->items[i].flags & MENU_ITEM_SEP)
            y += (int)(MENU_SEP_H * (uint32_t)s);
        else
            y += (int)(MENU_ITEM_H * (uint32_t)s);
    }
    return y;
}

/* 命中某菜单项，返回序号；分隔行或出界返回 -1 */
static int menu_item_at(const menu_level_t *lv, uint32_t mx, uint32_t my)
{
    int s = mscale();
    int y = (int)lv->rect.y + (int)(MENU_PAD_Y * (uint32_t)s);
    int x0 = (int)lv->rect.x;
    int x1 = x0 + (int)lv->rect.w;
    int i;

    if ((int)mx < x0 || (int)mx >= x1)
        return -1;
    for (i = 0; i < lv->def->count; i++)
    {
        const cs_menu_item_t *it = &lv->def->items[i];
        int ih = (it->flags & MENU_ITEM_SEP) ? (int)(MENU_SEP_H * (uint32_t)s)
                                             : (int)(MENU_ITEM_H * (uint32_t)s);

        if ((int)my >= y && (int)my < y + ih)
        {
            if (it->flags & MENU_ITEM_SEP)
                return -1;
            return i;
        }
        y += ih;
    }
    return -1;
}

static int menu_level_at(uint32_t mx, uint32_t my)
{
    int lv;

    for (lv = g_menu.depth - 1; lv >= 0; lv--)
    {
        const comp_rect_t *r = &g_menu.levels[lv].rect;

        if (mx >= r->x && mx < r->x + r->w && my >= r->y &&
            my < r->y + r->h)
            return lv;
    }
    return -1;
}

static int menu_first_selectable(const menu_level_t *lv)
{
    int i;

    for (i = 0; i < lv->def->count; i++)
    {
        const cs_menu_item_t *it = &lv->def->items[i];

        if ((it->flags & (MENU_ITEM_SEP | MENU_ITEM_DISABLED)) == 0)
            return i;
    }
    return -1;
}

static void menu_place_root(const cs_menu_t *def, uint32_t ax, uint32_t ay)
{
    menu_level_t *lv = &g_menu.levels[0];
    uint32_t w;
    uint32_t h;
    int hi;
    int ha;
    uint32_t work_h = menu_work_h();
    uint32_t x;
    uint32_t y;

    menu_measure(def, &w, &h, &hi, &ha);
    if (w > g_compositor.renderer.width)
        w = g_compositor.renderer.width;
    if (h > work_h)
        h = work_h;
    x = ax;
    y = ay;
    if (x + w > g_compositor.renderer.width)
        x = g_compositor.renderer.width > w ? g_compositor.renderer.width - w : 0;
    if (y + h > work_h)
        y = work_h > h ? work_h - h : 0;
    lv->def = def;
    lv->rect.x = x;
    lv->rect.y = y;
    lv->rect.w = w;
    lv->rect.h = h;
    lv->hover = -1;
    lv->from_index = -1;
    lv->has_icon = (uint32_t)hi;
    lv->has_arrow = (uint32_t)ha;
}

static int menu_place_sub(int parent_idx, int item_idx)
{
    menu_level_t *p;
    menu_level_t *lv;
    const cs_menu_item_t *it;
    uint32_t w;
    uint32_t h;
    int hi;
    int ha;
    int s = mscale();
    int work_h = (int)menu_work_h();
    int item_y;
    int x;
    int y;

    if (parent_idx < 0 || parent_idx + 1 >= MENU_MAX_DEPTH)
        return 0;
    p = &g_menu.levels[parent_idx];
    if (item_idx < 0 || item_idx >= p->def->count)
        return 0;
    it = &p->def->items[item_idx];
    if (it->submenu == NULL)
        return 0;
    menu_measure(it->submenu, &w, &h, &hi, &ha);
    lv = &g_menu.levels[parent_idx + 1];
    item_y = menu_item_y(p, item_idx);
    x = (int)p->rect.x + (int)p->rect.w - s;
    if (x + (int)w > (int)g_compositor.renderer.width)
        x = (int)p->rect.x - (int)w + s;
    if (x < 0)
        x = 0;
    y = item_y - (int)(MENU_PAD_Y * (uint32_t)s);
    if (y + (int)h > work_h)
        y = work_h - (int)h;
    if (y < 0)
        y = 0;
    lv->def = it->submenu;
    lv->rect.x = (uint32_t)x;
    lv->rect.y = (uint32_t)y;
    lv->rect.w = w;
    lv->rect.h = h;
    lv->hover = -1;
    lv->from_index = item_idx;
    lv->has_icon = (uint32_t)hi;
    lv->has_arrow = (uint32_t)ha;
    return 1;
}

/* ---- 图层构建 ---- */
static void menu_draw_shadow(menu_layer_t *L, const comp_rect_t *r)
{
    static const int grow[5] = {10, 8, 6, 4, 2};
    int s = mscale();
    int rad = (int)(MENU_RADIUS * (uint32_t)s);
    int i;

    for (i = 0; i < 5; i++)
    {
        int e = grow[i] * s;
        int x = (int)r->x - e;
        int y = (int)r->y - e + (int)(MENU_SHADOW_OFF * (uint32_t)s);
        int w = (int)r->w + 2 * e;
        int h = (int)r->h + 2 * e;

        layer_fill_round(L, x, y, w, h, (uint32_t)(rad + e), 0x00000000u,
                         14);
    }
}

static void menu_draw_level(menu_layer_t *L, const menu_level_t *lv,
                            int level_idx)
{
    int s = mscale();
    uint32_t rad = MENU_RADIUS * (uint32_t)s;
    uint32_t border = (uint32_t)s;
    const comp_rect_t *r = &lv->rect;
    int row_x = (int)r->x + (int)(MENU_ITEM_INSET * (uint32_t)s);
    int row_w = (int)r->w - 2 * (int)(MENU_ITEM_INSET * (uint32_t)s);
    int label_x = (int)r->x + (int)(MENU_CONTENT_X * (uint32_t)s);
    int icon_x = label_x;
    int arrow_x;
    int y;
    int i;

    if (lv->has_icon)
        label_x += (int)((MENU_ICON_SIZE + MENU_ICON_GAP) * (uint32_t)s);
    arrow_x = (int)r->x + (int)r->w - (int)(MENU_RIGHT_PAD * (uint32_t)s) -
              (int)(MENU_ARROW_W * (uint32_t)s);

    menu_draw_shadow(L, r);
    layer_fill_round(L, (int)r->x, (int)r->y, (int)r->w, (int)r->h, rad,
                     MENU_BORDER, 255);
    if (r->w > 2u * border && r->h > 2u * border)
    {
        layer_fill_round(L, (int)r->x + (int)border, (int)r->y + (int)border,
                         (int)r->w - 2 * (int)border,
                         (int)r->h - 2 * (int)border,
                         rad > border ? rad - border : 0, MENU_BG, 255);
    }

    y = (int)r->y + (int)(MENU_PAD_Y * (uint32_t)s);
    for (i = 0; i < lv->def->count; i++)
    {
        const cs_menu_item_t *it = &lv->def->items[i];
        int ih;
        int font_h = (int)(COMP_FONT_H * (uint32_t)s);
        int ty;
        int iy;
        uint32_t fg;

        if (it->flags & MENU_ITEM_SEP)
        {
            int line_y = y + (int)((MENU_SEP_H * (uint32_t)s) / 2u);
            int lx = (int)r->x + 8 * s;
            int lw = (int)r->w - 16 * s;

            if (lw > 0)
                layer_fill_rect(L, lx, line_y, lw, s, MENU_SEP, 255);
            y += (int)(MENU_SEP_H * (uint32_t)s);
            continue;
        }
        ih = (int)(MENU_ITEM_H * (uint32_t)s);
        iy = y;
        if (lv->hover == i ||
            (g_menu.press_level == level_idx && g_menu.press_item == i))
        {
            uint32_t hl = (g_menu.press_level == level_idx &&
                           g_menu.press_item == i)
                              ? MENU_PRESSED
                              : MENU_HOVER;

            layer_fill_round(L, row_x, iy, row_w, ih, 4u * (uint32_t)s, hl,
                             255);
        }
        fg = (it->flags & MENU_ITEM_DISABLED) ? MENU_FG_DISABLED : MENU_FG;
        ty = iy + (ih - font_h) / 2;
        if (lv->has_icon)
        {
            int icon_y = iy + (ih - (int)(MENU_ICON_SIZE * (uint32_t)s)) / 2;

            if (menu_cmd_checkable(it->cmd))
            {
                if (menu_cmd_checked(it->cmd))
                    layer_icon_mask(L, icon_x, icon_y, g_icon_check, fg);
            }
            else if (it->icon != MENU_ICON_NONE)
            {
                uint32_t ifg = (it->flags & MENU_ITEM_DISABLED)
                                   ? MENU_FG_DISABLED
                                   : MENU_ICON_FG;

                layer_icon_mask(L, icon_x, icon_y,
                                menu_icon_bitmap(it->icon), ifg);
            }
        }
        {
            const char *label = comp_tr(it->label);

            if (label[0] != '\0')
                layer_text(L, label_x, ty, label, fg);
        }
        if (it->submenu != NULL)
        {
            int icon_y = iy + (ih - (int)(MENU_ICON_SIZE * (uint32_t)s)) / 2;

            layer_icon_mask(L, arrow_x, icon_y, g_icon_chevron,
                            MENU_ARROW_FG);
        }
        y += ih;
    }
}

static void menu_build_layer(void)
{
    int s = mscale();
    uint32_t pad = MENU_SHADOW_PAD * (uint32_t)s;
    int x0;
    int y0;
    int x1;
    int y1;
    uint32_t w;
    uint32_t h;
    size_t need;
    int lv;

    g_layer.valid = 0;
    if (!g_menu.open || g_menu.depth <= 0)
        return;
    x0 = (int)g_menu.levels[0].rect.x;
    y0 = (int)g_menu.levels[0].rect.y;
    x1 = x0 + (int)g_menu.levels[0].rect.w;
    y1 = y0 + (int)g_menu.levels[0].rect.h;
    for (lv = 1; lv < g_menu.depth; lv++)
    {
        const comp_rect_t *r = &g_menu.levels[lv].rect;

        if ((int)r->x < x0)
            x0 = (int)r->x;
        if ((int)r->y < y0)
            y0 = (int)r->y;
        if ((int)(r->x + r->w) > x1)
            x1 = (int)(r->x + r->w);
        if ((int)(r->y + r->h) > y1)
            y1 = (int)(r->y + r->h);
    }
    x0 -= (int)pad;
    y0 -= (int)pad;
    x1 += (int)pad;
    y1 += (int)pad;
    if (x0 < 0)
        x0 = 0;
    if (y0 < 0)
        y0 = 0;
    if (x1 > (int)g_compositor.renderer.width)
        x1 = (int)g_compositor.renderer.width;
    if (y1 > (int)g_compositor.renderer.height)
        y1 = (int)g_compositor.renderer.height;
    if (x1 <= x0 || y1 <= y0)
        return;
    w = (uint32_t)(x1 - x0);
    h = (uint32_t)(y1 - y0);
    need = (size_t)w * (size_t)h;
    if (need > g_layer_cap)
    {
        uint32_t *np = (uint32_t *)malloc(need * sizeof(uint32_t));

        if (np == NULL)
            return;
        free(g_layer_px);
        g_layer_px = np;
        g_layer_cap = need;
    }
    g_layer.px = g_layer_px;
    g_layer.x = (uint32_t)x0;
    g_layer.y = (uint32_t)y0;
    g_layer.w = w;
    g_layer.h = h;
    memset(g_layer.px, 0, need * sizeof(uint32_t));
    for (lv = 0; lv < g_menu.depth; lv++)
        menu_draw_level(&g_layer, &g_menu.levels[lv], lv);
    g_layer.valid = 1;
}

static void menu_rebuild(void)
{
    menu_build_layer();
    g_compositor.renderer.dirty = 1;
}

/* ---- 交互 ---- */
static void menu_run_command(uint16_t cmd, uint32_t user)
{
    int slot_busy;

    switch (cmd)
    {
    case MENU_CMD_REFRESH:
        g_compositor.desktop.refresh(&g_compositor.desktop);
        g_compositor.renderer.repaint_all_composite(&g_compositor.renderer);
        log_success("COMP", "desktop refresh\n");
        break;
    case MENU_CMD_DISPLAY_SETTINGS:
        slot_busy = g_compositor.ipc.spawn_busy(&g_compositor.ipc, SPAWN_SLOT_SETTINGS, g_compositor.desktop.now_ms);
        if (slot_busy)
        {
            log_failure("COMP", "settings still launching, click ignored\n");
        }
        else
        {
            log_success("COMP", "menu open display settings\n");
            g_compositor.ipc.spawn_settings(&g_compositor.ipc);
        }
        break;
    case MENU_CMD_PERSONALIZE:
        slot_busy = g_compositor.ipc.spawn_busy(&g_compositor.ipc, SPAWN_SLOT_SETTINGS, g_compositor.desktop.now_ms);
        if (slot_busy)
        {
            log_failure("COMP", "settings still launching, click ignored\n");
        }
        else
        {
            log_success("COMP", "menu open personalize\n");
            g_compositor.ipc.spawn_settings(&g_compositor.ipc);
        }
        break;
    case MENU_CMD_OPEN_ICON:
        g_compositor.desktop.open_item(&g_compositor.desktop, (int)user);
        break;
    case MENU_CMD_RENAME_ICON:
        if (g_compositor.desktop.rename_begin(&g_compositor.desktop, (int)user))
        {
            repaint_desktop_icons();
            log_success("COMP", "desktop rename begin %d\n", (int)user);
        }
        break;
    case MENU_CMD_DELETE_ICON:
        if (g_compositor.desktop.delete_item(&g_compositor.desktop, (int)user))
            g_compositor.renderer.repaint_all_composite(&g_compositor.renderer);
        break;
    case MENU_CMD_PROPERTIES:
        log_success("COMP", "icon properties\n");
        break;
    case MENU_CMD_TASKBAR_SETTINGS:
        slot_busy = g_compositor.ipc.spawn_busy(&g_compositor.ipc, SPAWN_SLOT_SETTINGS, g_compositor.desktop.now_ms);
        if (slot_busy)
        {
            log_failure("COMP", "settings still launching, click ignored\n");
        }
        else
        {
            log_success("COMP", "taskbar open settings\n");
            g_compositor.ipc.spawn_settings(&g_compositor.ipc);
        }
        break;
    case MENU_CMD_SHOW_DESKTOP:
    {
        cs_window_t *w;

        for (w = g_compositor.desktop.first_window(&g_compositor.desktop); w != NULL; w = g_compositor.desktop.next_window(&g_compositor.desktop, w))
        {
            if (!w->minimized)
                win_minimize(w);
        }
        log_success("COMP", "show desktop\n");
        break;
    }
    case MENU_CMD_VIEW_LARGE:
        g_compositor.desktop.set_icon_size(&g_compositor.desktop, DESK_SIZE_LARGE);
        g_compositor.renderer.repaint_all_composite(&g_compositor.renderer);
        log_success("COMP", "desktop view large\n");
        break;
    case MENU_CMD_VIEW_MEDIUM:
        g_compositor.desktop.set_icon_size(&g_compositor.desktop, DESK_SIZE_MEDIUM);
        g_compositor.renderer.repaint_all_composite(&g_compositor.renderer);
        log_success("COMP", "desktop view medium\n");
        break;
    case MENU_CMD_VIEW_SMALL:
        g_compositor.desktop.set_icon_size(&g_compositor.desktop, DESK_SIZE_SMALL);
        g_compositor.renderer.repaint_all_composite(&g_compositor.renderer);
        log_success("COMP", "desktop view small\n");
        break;
    case MENU_CMD_VIEW_AUTO_ARRANGE:
        g_compositor.desktop.toggle_auto_arrange(&g_compositor.desktop);
        g_compositor.renderer.repaint_all_composite(&g_compositor.renderer);
        log_success("COMP", "desktop auto arrange %d\n",
                    g_compositor.desktop.get_auto_arrange(&g_compositor.desktop));
        break;
    case MENU_CMD_VIEW_ALIGN_GRID:
        g_compositor.desktop.toggle_align_grid(&g_compositor.desktop);
        g_compositor.renderer.repaint_all_composite(&g_compositor.renderer);
        log_success("COMP", "desktop align grid %d\n",
                    g_compositor.desktop.get_align_grid(&g_compositor.desktop));
        break;
    case MENU_CMD_VIEW_SHOW_ICONS:
        g_compositor.desktop.toggle_show_icons(&g_compositor.desktop);
        g_compositor.renderer.repaint_all_composite(&g_compositor.renderer);
        log_success("COMP", "desktop show icons %d\n",
                    g_compositor.desktop.get_show_icons(&g_compositor.desktop));
        break;
    case MENU_CMD_SORT_NAME:
        g_compositor.desktop.set_sort(&g_compositor.desktop, DESK_SORT_NAME);
        g_compositor.renderer.repaint_all_composite(&g_compositor.renderer);
        log_success("COMP", "desktop sort name\n");
        break;
    case MENU_CMD_SORT_SIZE:
        g_compositor.desktop.set_sort(&g_compositor.desktop, DESK_SORT_SIZE);
        g_compositor.renderer.repaint_all_composite(&g_compositor.renderer);
        log_success("COMP", "desktop sort size\n");
        break;
    case MENU_CMD_SORT_TYPE:
        g_compositor.desktop.set_sort(&g_compositor.desktop, DESK_SORT_TYPE);
        g_compositor.renderer.repaint_all_composite(&g_compositor.renderer);
        log_success("COMP", "desktop sort type\n");
        break;
    case MENU_CMD_SORT_DATE:
        g_compositor.desktop.set_sort(&g_compositor.desktop, DESK_SORT_DATE);
        g_compositor.renderer.repaint_all_composite(&g_compositor.renderer);
        log_success("COMP", "desktop sort date\n");
        break;
    case MENU_CMD_NEW_FOLDER:
        if (g_compositor.desktop.new_item(&g_compositor.desktop, DESK_KIND_FOLDER))
            g_compositor.renderer.repaint_all_composite(&g_compositor.renderer);
        break;
    case MENU_CMD_NEW_SHORTCUT:
        log_success("COMP", "desktop new shortcut\n");
        break;
    case MENU_CMD_NEW_DOCUMENT:
        if (g_compositor.desktop.new_item(&g_compositor.desktop, DESK_KIND_FILE))
            g_compositor.renderer.repaint_all_composite(&g_compositor.renderer);
        break;
    default:
        break;
    }
}

static void menu_activate_item(int lv_idx, int item_idx)
{
    menu_level_t *lv;
    const cs_menu_item_t *it;
    uint16_t cmd;
    uint32_t user;

    if (lv_idx < 0 || lv_idx >= g_menu.depth)
        return;
    lv = &g_menu.levels[lv_idx];
    if (item_idx < 0 || item_idx >= lv->def->count)
        return;
    it = &lv->def->items[item_idx];
    if (it->flags & (MENU_ITEM_SEP | MENU_ITEM_DISABLED))
        return;
    if (it->submenu != NULL)
    {
        g_menu.levels[lv_idx].hover = item_idx;
        if (menu_place_sub(lv_idx, item_idx))
        {
            g_menu.depth = lv_idx + 2;
            g_menu.levels[lv_idx + 1].hover =
                menu_first_selectable(&g_menu.levels[lv_idx + 1]);
            menu_rebuild();
        }
        return;
    }
    cmd = it->cmd;
    user = g_menu.user;
    menu_close();
    if (cmd != MENU_CMD_NONE)
        menu_run_command(cmd, user);
}

static void menu_open_root(const cs_menu_t *root, uint32_t x, uint32_t y,
                           uint32_t user)
{
    g_menu.open = 1;
    g_menu.depth = 1;
    g_menu.user = user;
    g_menu.press_level = -1;
    g_menu.press_item = -1;
    menu_place_root(root, x, y);
    menu_rebuild();
}

void menu_open_desktop(uint32_t x, uint32_t y)
{
    menu_open_root(&g_desktop_menu, x, y, 0);
}

void menu_open_desktop_icon(uint32_t x, uint32_t y, int icon)
{
    if (icon < 0)
        return;
    menu_open_root(g_compositor.desktop.item_is_app(&g_compositor.desktop, icon) ? &g_icon_app_menu
                                             : &g_icon_file_menu,
                   x, y, (uint32_t)icon);
}

void menu_open_taskbar(uint32_t x, uint32_t y)
{
    menu_open_root(&g_taskbar_menu, x, y, 0);
}

void menu_close(void)
{
    if (!g_menu.open && !g_layer.valid)
        return;
    g_menu.open = 0;
    g_menu.depth = 0;
    g_menu.press_level = -1;
    g_menu.press_item = -1;
    g_layer.valid = 0;
    g_compositor.renderer.dirty = 1;
}

int menu_is_open(void)
{
    return g_menu.open;
}

int menu_on_button(uint16_t code, int value, uint32_t x, uint32_t y)
{
    if (!g_menu.open)
        return 0;
    if (code == INPUT_BTN_RIGHT)
    {
        if (value)
            menu_close();
        return 1;
    }
    if (code != INPUT_BTN_LEFT)
        return 1;
    if (value)
    {
        int lv = menu_level_at(x, y);
        int idx;
        const cs_menu_item_t *it;

        if (lv < 0)
        {
            menu_close();
            return 1;
        }
        idx = menu_item_at(&g_menu.levels[lv], x, y);
        if (idx < 0)
        {
            g_menu.press_level = -1;
            g_menu.press_item = -1;
            return 1;
        }
        it = &g_menu.levels[lv].def->items[idx];
        if (it->flags & MENU_ITEM_DISABLED)
            return 1;
        if (it->submenu != NULL)
        {
            g_menu.press_level = -1;
            g_menu.press_item = -1;
            menu_activate_item(lv, idx);
            return 1;
        }
        g_menu.press_level = lv;
        g_menu.press_item = idx;
        g_menu.levels[lv].hover = idx;
        menu_rebuild();
    }
    else
    {
        if (g_menu.press_level >= 0)
        {
            int lv = g_menu.press_level;
            int idx = g_menu.press_item;
            int clv;
            int cidx;

            g_menu.press_level = -1;
            g_menu.press_item = -1;
            clv = menu_level_at(x, y);
            cidx = clv >= 0 ? menu_item_at(&g_menu.levels[clv], x, y) : -1;
            if (clv == lv && cidx == idx)
            {
                menu_activate_item(lv, idx);
                return 1;
            }
            menu_rebuild();
        }
    }
    return 1;
}

int menu_on_motion(uint32_t x, uint32_t y)
{
    int changed = 0;
    int lv;
    int idx;

    if (!g_menu.open)
        return 0;
    lv = menu_level_at(x, y);
    if (lv < 0)
    {
        int i;

        for (i = 0; i < g_menu.depth; i++)
        {
            int keep = (i + 1 < g_menu.depth &&
                        g_menu.levels[i + 1].from_index ==
                            g_menu.levels[i].hover);

            if (!keep && g_menu.levels[i].hover != -1)
            {
                g_menu.levels[i].hover = -1;
                changed = 1;
            }
        }
        if (changed)
            menu_rebuild();
        return 1;
    }
    idx = menu_item_at(&g_menu.levels[lv], x, y);
    if (idx >= 0 &&
        (g_menu.levels[lv].def->items[idx].flags & MENU_ITEM_DISABLED))
        idx = -1;
    if (g_menu.levels[lv].hover != idx)
    {
        g_menu.levels[lv].hover = idx;
        changed = 1;
    }
    if (idx >= 0 && g_menu.levels[lv].def->items[idx].submenu != NULL)
    {
        const cs_menu_item_t *it = &g_menu.levels[lv].def->items[idx];

        if (g_menu.depth > lv + 1 &&
            (g_menu.levels[lv + 1].from_index != idx ||
             g_menu.levels[lv + 1].def != it->submenu))
        {
            g_menu.depth = lv + 1;
            changed = 1;
        }
        if (g_menu.depth <= lv + 1 && lv + 1 < MENU_MAX_DEPTH)
        {
            if (menu_place_sub(lv, idx))
            {
                g_menu.depth = lv + 2;
                changed = 1;
            }
        }
    }
    else if (g_menu.depth > lv + 1)
    {
        g_menu.depth = lv + 1;
        changed = 1;
    }
    if (changed)
        menu_rebuild();
    return 1;
}

static int menu_next_selectable(const menu_level_t *lv, int from, int dir)
{
    int n = lv->def->count;
    int i;
    int idx;

    if (n <= 0)
        return -1;
    if (from < 0)
        from = dir > 0 ? n - 1 : 0;
    for (i = 0; i < n; i++)
    {
        idx = ((from + dir * (i + 1)) % n + n) % n;
        if ((lv->def->items[idx].flags &
             (MENU_ITEM_SEP | MENU_ITEM_DISABLED)) == 0)
            return idx;
    }
    return -1;
}

int menu_on_key(uint16_t code, int value)
{
    if (!g_menu.open)
        return 0;
    if (value != INPUT_KEY_PRESS)
        return 1;
    if (code == INPUT_KEY_ESC)
    {
        menu_close();
        return 1;
    }
    if (code == INPUT_KEY_UP || code == INPUT_KEY_DOWN)
    {
        menu_level_t *lv = &g_menu.levels[g_menu.depth - 1];
        int next = menu_next_selectable(lv, lv->hover,
                                        code == INPUT_KEY_DOWN ? 1 : -1);

        if (next >= 0 && lv->hover != next)
        {
            lv->hover = next;
            menu_rebuild();
        }
        return 1;
    }
    if (code == INPUT_KEY_RIGHT)
    {
        int lv_idx = g_menu.depth - 1;

        if (g_menu.levels[lv_idx].hover >= 0)
            menu_activate_item(lv_idx, g_menu.levels[lv_idx].hover);
        return 1;
    }
    if (code == INPUT_KEY_LEFT)
    {
        if (g_menu.depth > 1)
        {
            g_menu.depth--;
            menu_rebuild();
        }
        else
        {
            menu_close();
        }
        return 1;
    }
    if (code == INPUT_KEY_ENTER)
    {
        int lv_idx = g_menu.depth - 1;
        int idx = g_menu.levels[lv_idx].hover;

        if (idx >= 0)
            menu_activate_item(lv_idx, idx);
        return 1;
    }
    return 1;
}

/* ---- present 叠加接口 ---- */
int menu_bounds(comp_rect_t *r)
{
    if (r == NULL || !g_menu.open || !g_layer.valid || g_layer.px == NULL)
        return 0;
    r->x = g_layer.x;
    r->y = g_layer.y;
    r->w = g_layer.w;
    r->h = g_layer.h;
    return 1;
}

void menu_draw_overlay(uint32_t *dst, uint32_t stride, uint32_t width,
                       uint32_t height)
{
    uint32_t i;
    uint32_t j;

    if (dst == NULL || !g_menu.open || !g_layer.valid || g_layer.px == NULL)
        return;
    for (j = 0; j < g_layer.h; j++)
    {
        uint32_t sy = g_layer.y + j;
        unsigned long doff;
        unsigned long soff;

        if (sy >= height)
            continue;
        doff = (unsigned long)sy * stride + g_layer.x;
        soff = (unsigned long)j * g_layer.w;
        for (i = 0; i < g_layer.w; i++)
        {
            uint32_t sx = g_layer.x + i;
            uint32_t sp;
            uint32_t sa;
            uint32_t d;

            if (sx >= width)
                break;
            sp = g_layer.px[soff + i];
            sa = sp >> 24;
            if (sa == 0)
                continue;
            if (sa == 255)
            {
                dst[doff + i] = sp & 0x00FFFFFFu;
                continue;
            }
            d = dst[doff + i];
            {
                uint32_t inv = 255u - sa;
                uint32_t r = ((sp >> 16) & 0xFFu) +
                             (((d >> 16) & 0xFFu) * inv + 127u) / 255u;
                uint32_t g = ((sp >> 8) & 0xFFu) +
                             (((d >> 8) & 0xFFu) * inv + 127u) / 255u;
                uint32_t b = (sp & 0xFFu) +
                             ((d & 0xFFu) * inv + 127u) / 255u;

                if (r > 255)
                    r = 255;
                if (g > 255)
                    g = 255;
                if (b > 255)
                    b = 255;
                dst[doff + i] = (r << 16) | (g << 8) | b;
            }
        }
    }
}
