#include "comp.h"
#include "desktop.h"
#include "i18n.h"
#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#include <dirent.h>
#include <fcntl.h>
#include <sys/stat.h>
#include <system_defs.h>

typedef struct desk_item
{
    uint8_t kind;      /* DESK_KIND_* */
    uint8_t app_index; /* 0..2 对应内置应用 */
    char name[DESK_NAME_MAX];
    uint64_t size;
    int64_t mtime;
    int32_t x;
    int32_t y;
} desk_item_t;

static const cs_desk_icon_style_t g_desk_styles[3] = {
    {.cell_w = 104,
     .cell_h = 88,
     .glyph_w = 80,
     .glyph_h = 60,
     .label_gap = 4,
     .font_w = COMP_FONT_W,
     .font_h = COMP_FONT_H,
     .origin_x = 16,
     .origin_y = 16,
     .gap_x = 8,
     .gap_y = 8,
     .sel_bg = 0x00305A7Cu,
     .label_fg = 0x00FFFFFFu,
     .label_sel_fg = 0x00FFFFFFu},
    {.cell_w = 88,
     .cell_h = 68,
     .glyph_w = 64,
     .glyph_h = 48,
     .label_gap = 4,
     .font_w = COMP_FONT_W,
     .font_h = COMP_FONT_H,
     .origin_x = 16,
     .origin_y = 16,
     .gap_x = 8,
     .gap_y = 8,
     .sel_bg = 0x00305A7Cu,
     .label_fg = 0x00FFFFFFu,
     .label_sel_fg = 0x00FFFFFFu},
    {.cell_w = 68,
     .cell_h = 52,
     .glyph_w = 36,
     .glyph_h = 27,
     .label_gap = 2,
     .font_w = COMP_FONT_W,
     .font_h = COMP_FONT_H,
     .origin_x = 16,
     .origin_y = 16,
     .gap_x = 8,
     .gap_y = 8,
     .sel_bg = 0x00305A7Cu,
     .label_fg = 0x00FFFFFFu,
     .label_sel_fg = 0x00FFFFFFu},
};

static const char *const g_app_names[3] = {"explorer", "terminal", "notepad"};
static const uint16_t g_app_label_ids[3] = {
    STR_APP_EXPLORER, STR_APP_TERMINAL, STR_APP_NOTEPAD};

static desk_item_t g_items[DESK_MAX_ITEMS];
static int g_count;
static uint8_t g_selected[DESK_MAX_ITEMS];
int g_desk_sel = -1;

static int g_view_size = DESK_SIZE_MEDIUM;
static int g_sort_mode = DESK_SORT_NAME;
static int g_auto_arrange;
static int g_align_grid = 1;
static int g_show_icons = 1;

static int g_drag_active;
static int32_t g_drag_mx0;
static int32_t g_drag_my0;
static int32_t g_drag_x0[DESK_MAX_ITEMS];
static int32_t g_drag_y0[DESK_MAX_ITEMS];

static int g_rename_active;
static int g_rename_idx = -1;
static char g_rename_buf[DESK_NAME_MAX];
static int g_rename_len;
static int g_rename_shift;

static int desk_scale(void)
{
    return g_scale < 1 ? 1 : (int)g_scale;
}

static uint32_t desk_work_h(void)
{
    uint32_t bh = taskbar_h();

    return g_height > bh ? g_height - bh : g_height;
}

static void desk_bounds(uint32_t *cell_w, uint32_t *cell_h, uint32_t *step_x,
                        uint32_t *step_y, uint32_t *origin_x,
                        uint32_t *origin_y)
{
    const cs_desk_icon_style_t *st = &g_desk_styles[g_view_size];
    uint32_t s = (uint32_t)desk_scale();

    *cell_w = st->cell_w * s;
    *cell_h = st->cell_h * s;
    *step_x = (st->cell_w + st->gap_x) * s;
    *step_y = (st->cell_h + st->gap_y) * s;
    *origin_x = st->origin_x * s;
    *origin_y = st->origin_y * s;
}

static int32_t clamp_i32(int32_t v, int32_t max)
{
    if (v < 0)
        return 0;
    if (v > max)
        return max;
    return v;
}

static void desk_clamp_item(desk_item_t *it)
{
    uint32_t cw;
    uint32_t ch;
    uint32_t sx;
    uint32_t sy;
    uint32_t ox;
    uint32_t oy;
    uint32_t wh = desk_work_h();
    int32_t maxx;
    int32_t maxy;

    desk_bounds(&cw, &ch, &sx, &sy, &ox, &oy);
    maxx = g_width > cw ? (int32_t)(g_width - cw) : 0;
    maxy = wh > ch ? (int32_t)(wh - ch) : 0;
    it->x = clamp_i32(it->x, maxx);
    it->y = clamp_i32(it->y, maxy);
}

static void desk_snap_item(desk_item_t *it)
{
    uint32_t cw;
    uint32_t ch;
    uint32_t sx;
    uint32_t sy;
    uint32_t ox;
    uint32_t oy;
    uint32_t wh = desk_work_h();
    uint32_t rows;
    int32_t maxx;
    int32_t maxy;

    desk_bounds(&cw, &ch, &sx, &sy, &ox, &oy);
    maxx = g_width > cw ? (int32_t)(g_width - cw) : 0;
    maxy = wh > ch ? (int32_t)(wh - ch) : 0;
    rows = sy != 0 ? (wh > oy ? (wh - oy) / sy : 0) : 0;
    if (rows < 1)
        rows = 1;
    if (it->x < (int32_t)ox)
        it->x = (int32_t)ox;
    else
        it->x = (int32_t)ox + ((it->x - (int32_t)ox + (int32_t)sx / 2) /
                               (int32_t)sx) *
                                  (int32_t)sx;
    if (it->y < (int32_t)oy)
        it->y = (int32_t)oy;
    else
        it->y = (int32_t)oy + ((it->y - (int32_t)oy + (int32_t)sy / 2) /
                               (int32_t)sy) *
                                  (int32_t)sy;
    if (it->y >= (int32_t)(oy + rows * sy))
        it->y = (int32_t)(oy + (rows - 1) * sy);
    it->x = clamp_i32(it->x, maxx);
    it->y = clamp_i32(it->y, maxy);
}

static void desk_layout(int reset)
{
    uint32_t cw;
    uint32_t ch;
    uint32_t sx;
    uint32_t sy;
    uint32_t ox;
    uint32_t oy;
    uint32_t wh = desk_work_h();
    uint32_t rows;
    int i;

    desk_bounds(&cw, &ch, &sx, &sy, &ox, &oy);
    rows = sy != 0 ? (wh > oy ? (wh - oy) / sy : 0) : 0;
    if (rows < 1)
        rows = 1;
    for (i = 0; i < g_count; i++)
    {
        if (reset || g_auto_arrange)
        {
            uint32_t col = (uint32_t)i / rows;
            uint32_t row = (uint32_t)i % rows;

            g_items[i].x = (int32_t)(ox + col * sx);
            g_items[i].y = (int32_t)(oy + row * sy);
        }
        desk_clamp_item(&g_items[i]);
    }
}

static void desk_clear_selection(void)
{
    memset(g_selected, 0, sizeof(g_selected));
    g_desk_sel = -1;
}

static const char *desk_sort_key(const desk_item_t *it)
{
    if (it->kind == DESK_KIND_APP && it->app_index < 3)
        return g_app_names[it->app_index];
    return it->name;
}

static int desk_name_cmp(const char *a, const char *b)
{
    unsigned char ca;
    unsigned char cb;

    while (*a != '\0' && *b != '\0')
    {
        ca = (unsigned char)*a++;
        cb = (unsigned char)*b++;
        if (ca >= 'A' && ca <= 'Z')
            ca = (unsigned char)(ca - 'A' + 'a');
        if (cb >= 'A' && cb <= 'Z')
            cb = (unsigned char)(cb - 'A' + 'a');
        if (ca != cb)
            return ca < cb ? -1 : 1;
    }
    if (*a == '\0' && *b == '\0')
        return 0;
    return *a == '\0' ? -1 : 1;
}

static int desk_kind_rank(const desk_item_t *it)
{
    if (it->kind == DESK_KIND_FOLDER)
        return 0;
    if (it->kind == DESK_KIND_FILE)
        return 1;
    return 2;
}

static int desk_item_less(const desk_item_t *a, const desk_item_t *b)
{
    int c;

    if (g_sort_mode == DESK_SORT_SIZE)
    {
        if (a->size != b->size)
            return a->size > b->size;
    }
    else if (g_sort_mode == DESK_SORT_TYPE)
    {
        int ra = desk_kind_rank(a);
        int rb = desk_kind_rank(b);

        if (ra != rb)
            return ra < rb;
    }
    else if (g_sort_mode == DESK_SORT_DATE)
    {
        if (a->mtime != b->mtime)
            return a->mtime > b->mtime;
    }
    c = desk_name_cmp(desk_sort_key(a), desk_sort_key(b));
    return c < 0;
}

static void desk_sort_items(void)
{
    int i;
    int j;

    for (i = 1; i < g_count; i++)
    {
        desk_item_t key = g_items[i];

        j = i - 1;
        while (j >= 0 && desk_item_less(&key, &g_items[j]))
        {
            g_items[j + 1] = g_items[j];
            j--;
        }
        g_items[j + 1] = key;
    }
}

static void desk_add_dynamic(const char *name, int is_dir, uint64_t size,
                             int64_t mtime)
{
    desk_item_t *it;

    if (g_count >= DESK_MAX_ITEMS || name == NULL || name[0] == '\0')
        return;
    if (name[0] == '.' &&
        (name[1] == '\0' || (name[1] == '.' && name[2] == '\0')))
        return;
    it = &g_items[g_count++];
    memset(it, 0, sizeof(*it));
    it->kind = is_dir ? DESK_KIND_FOLDER : DESK_KIND_FILE;
    strncpy(it->name, name, sizeof(it->name) - 1);
    it->size = size;
    it->mtime = mtime;
}

static void desk_load_items(void)
{
    int i;
    DIR *d;
    struct dirent *de;

    g_count = 0;
    for (i = 0; i < 3; i++)
    {
        desk_item_t *it = &g_items[g_count++];

        memset(it, 0, sizeof(*it));
        it->kind = DESK_KIND_APP;
        it->app_index = (uint8_t)i;
    }
    d = opendir(CSOS_DESKTOP_DIR);
    if (d != NULL)
    {
        while ((de = readdir(d)) != NULL)
        {
            char path[256];
            struct stat st;
            unsigned long n = 0;
            unsigned long l = strlen(CSOS_DESKTOP_DIR);

            if (g_count >= DESK_MAX_ITEMS)
                break;
            for (n = 0; n < l && n + 1 < sizeof(path); n++)
                path[n] = CSOS_DESKTOP_DIR[n];
            if (n > 0 && path[n - 1] != '/' && n + 1 < sizeof(path))
                path[n++] = '/';
            {
                unsigned long k = 0;

                while (de->d_name[k] != '\0' && n + 1 < sizeof(path) &&
                       k + 1 < DESK_NAME_MAX)
                {
                    path[n++] = de->d_name[k++];
                }
            }
            path[n] = '\0';
            if (stat(path, &st) != 0)
                continue;
            desk_add_dynamic(de->d_name, S_ISDIR(st.st_mode) ? 1 : 0,
                             (uint64_t)st.st_size, (int64_t)st.st_mtime);
        }
        closedir(d);
    }
    desk_sort_items();
}

static int desk_find_dynamic(const char *name)
{
    int i;

    for (i = 0; i < g_count; i++)
    {
        if (g_items[i].kind != DESK_KIND_APP &&
            strcmp(g_items[i].name, name) == 0)
            return i;
    }
    return -1;
}

void desktop_reload(void)
{
    desk_clear_selection();
    desk_load_items();
    desk_layout(1);
}

void desktop_init(void)
{
    g_view_size = DESK_SIZE_MEDIUM;
    g_sort_mode = DESK_SORT_NAME;
    g_auto_arrange = 0;
    g_align_grid = 1;
    g_show_icons = 1;
    g_drag_active = 0;
    g_rename_active = 0;
    g_rename_idx = -1;
    desktop_reload();
}

void desktop_refresh(void)
{
    desk_clear_selection();
    desk_load_items();
    desk_layout(1);
}

int desktop_icon_count(void)
{
    return g_show_icons ? g_count : 0;
}

const cs_desk_icon_style_t *desktop_icon_style(void)
{
    return &g_desk_styles[g_view_size];
}

void desktop_icon_rect(int n, comp_rect_t *r)
{
    const cs_desk_icon_style_t *st = &g_desk_styles[g_view_size];
    uint32_t s = (uint32_t)desk_scale();

    r->x = 0;
    r->y = 0;
    r->w = 0;
    r->h = 0;
    if (!g_show_icons || n < 0 || n >= g_count)
        return;
    r->x = (uint32_t)g_items[n].x;
    r->y = (uint32_t)g_items[n].y;
    r->w = st->cell_w * s;
    r->h = st->cell_h * s;
}

int desktop_icon_at(uint32_t x, uint32_t y)
{
    int n;

    if (!g_show_icons)
        return -1;
    for (n = g_count - 1; n >= 0; n--)
    {
        comp_rect_t r;

        desktop_icon_rect(n, &r);
        if (r.w != 0 && r.h != 0 && x >= r.x && x < r.x + r.w && y >= r.y &&
            y < r.y + r.h)
            return n;
    }
    return -1;
}

int desktop_icons_bbox(comp_rect_t *r)
{
    int i;
    int have = 0;
    uint32_t x0 = 0;
    uint32_t y0 = 0;
    uint32_t x1 = 0;
    uint32_t y1 = 0;

    if (!g_show_icons || g_count <= 0)
        return 0;
    for (i = 0; i < g_count; i++)
    {
        comp_rect_t ir;

        desktop_icon_rect(i, &ir);
        if (ir.w == 0 || ir.h == 0)
            continue;
        if (!have)
        {
            x0 = ir.x;
            y0 = ir.y;
            x1 = ir.x + ir.w;
            y1 = ir.y + ir.h;
            have = 1;
        }
        else
        {
            if (ir.x < x0)
                x0 = ir.x;
            if (ir.y < y0)
                y0 = ir.y;
            if (ir.x + ir.w > x1)
                x1 = ir.x + ir.w;
            if (ir.y + ir.h > y1)
                y1 = ir.y + ir.h;
        }
    }
    if (!have)
        return 0;
    if (g_rename_active && g_rename_idx >= 0 && g_rename_idx < g_count)
    {
        comp_rect_t ir;
        uint32_t pad = (uint32_t)(128 * desk_scale());

        desktop_icon_rect(g_rename_idx, &ir);
        if (ir.w != 0)
        {
            if (ir.x > pad)
                x0 = ir.x - pad;
            else
                x0 = 0;
            if (ir.x + ir.w + pad > x1)
                x1 = ir.x + ir.w + pad;
            if (x1 > g_width)
                x1 = g_width;
            if (ir.y + ir.h + 4u * (uint32_t)desk_scale() > y1)
                y1 = ir.y + ir.h + 4u * (uint32_t)desk_scale();
            if (y1 > g_height)
                y1 = g_height;
        }
    }
    r->x = x0;
    r->y = y0;
    r->w = x1 - x0;
    r->h = y1 - y0;
    return 1;
}

int desktop_item_kind(int n)
{
    if (n < 0 || n >= g_count)
        return -1;
    return g_items[n].kind;
}

int desktop_item_is_app(int n)
{
    return desktop_item_kind(n) == DESK_KIND_APP;
}

const char *desktop_item_app(int n)
{
    if (n < 0 || n >= g_count || g_items[n].kind != DESK_KIND_APP ||
        g_items[n].app_index >= 3)
        return NULL;
    return g_app_names[g_items[n].app_index];
}

const char *desktop_item_label(int n)
{
    if (n < 0 || n >= g_count)
        return "";
    if (g_items[n].kind == DESK_KIND_APP && g_items[n].app_index < 3)
        return comp_tr(g_app_label_ids[g_items[n].app_index]);
    return g_items[n].name;
}

int desktop_selected_count(void)
{
    int i;
    int n = 0;

    if (!g_show_icons)
        return 0;
    for (i = 0; i < g_count; i++)
        n += g_selected[i] ? 1 : 0;
    return n;
}

int desktop_is_selected(int n)
{
    if (!g_show_icons || n < 0 || n >= g_count)
        return 0;
    return g_selected[n] ? 1 : 0;
}

void desktop_select_one(int n)
{
    desk_clear_selection();
    if (!g_show_icons || n < 0 || n >= g_count)
        return;
    g_selected[n] = 1;
    g_desk_sel = n;
}

void desktop_clear_selection(void)
{
    desk_clear_selection();
}

int desktop_select_band(uint32_t x0, uint32_t y0, uint32_t x1, uint32_t y1)
{
    int i;
    int count = 0;
    uint32_t t;

    desk_clear_selection();
    if (!g_show_icons)
        return 0;
    if (x0 > x1)
    {
        t = x0;
        x0 = x1;
        x1 = t;
    }
    if (y0 > y1)
    {
        t = y0;
        y0 = y1;
        y1 = t;
    }
    for (i = 0; i < g_count; i++)
    {
        comp_rect_t r;

        desktop_icon_rect(i, &r);
        if (r.w == 0 || r.h == 0)
            continue;
        if (r.x < x1 && r.x + r.w > x0 && r.y < y1 && r.y + r.h > y0)
        {
            g_selected[i] = 1;
            g_desk_sel = i;
            count++;
        }
    }
    return count;
}

int desktop_drag_active(void)
{
    return g_drag_active;
}

int desktop_drag_start(int anchor, uint32_t mx, uint32_t my)
{
    int i;
    int any = 0;

    if (!g_show_icons || g_auto_arrange || anchor < 0 || anchor >= g_count)
        return 0;
    if (!g_selected[anchor])
        desktop_select_one(anchor);
    if (desktop_selected_count() <= 0)
        return 0;
    g_drag_active = 1;
    g_drag_mx0 = (int32_t)mx;
    g_drag_my0 = (int32_t)my;
    for (i = 0; i < g_count; i++)
    {
        g_drag_x0[i] = g_items[i].x;
        g_drag_y0[i] = g_items[i].y;
        if (g_selected[i])
            any = 1;
    }
    if (!any)
    {
        g_drag_active = 0;
        return 0;
    }
    return 1;
}

int desktop_drag_move(uint32_t mx, uint32_t my)
{
    int i;
    int changed = 0;
    int32_t dx;
    int32_t dy;

    if (!g_drag_active)
        return 0;
    dx = (int32_t)mx - g_drag_mx0;
    dy = (int32_t)my - g_drag_my0;
    for (i = 0; i < g_count; i++)
    {
        int32_t nx;
        int32_t ny;

        if (!g_selected[i])
            continue;
        nx = g_drag_x0[i] + dx;
        ny = g_drag_y0[i] + dy;
        {
            uint32_t cw;
            uint32_t ch;
            uint32_t sx;
            uint32_t sy;
            uint32_t ox;
            uint32_t oy;
            uint32_t wh = desk_work_h();
            int32_t maxx;
            int32_t maxy;

            desk_bounds(&cw, &ch, &sx, &sy, &ox, &oy);
            maxx = g_width > cw ? (int32_t)(g_width - cw) : 0;
            maxy = wh > ch ? (int32_t)(wh - ch) : 0;
            nx = clamp_i32(nx, maxx);
            ny = clamp_i32(ny, maxy);
        }
        if (nx != g_items[i].x || ny != g_items[i].y)
        {
            g_items[i].x = nx;
            g_items[i].y = ny;
            changed = 1;
        }
    }
    return changed;
}

void desktop_drag_end(void)
{
    int i;

    if (!g_drag_active)
        return;
    g_drag_active = 0;
    if (g_align_grid)
    {
        for (i = 0; i < g_count; i++)
        {
            if (g_selected[i])
                desk_snap_item(&g_items[i]);
        }
    }
    desk_layout(0);
}

void desktop_open_item(int n)
{
    int kind;

    if (n < 0 || n >= g_count)
        return;
    kind = g_items[n].kind;
    if (kind == DESK_KIND_APP)
    {
        desktop_open_icon((int)g_items[n].app_index);
        return;
    }
    if (kind == DESK_KIND_FOLDER)
    {
        if (spawn_busy(SPAWN_SLOT_EXPLORER, g_now_ms))
            return;
        log_success("COMP", "desktop open folder %s\n", g_items[n].name);
        spawn_explorer();
    }
    else
    {
        if (spawn_busy(SPAWN_SLOT_NOTEPAD, g_now_ms))
            return;
        log_success("COMP", "desktop open file %s\n", g_items[n].name);
        spawn_notepad();
    }
}

static int desk_make_path(const char *name, char *out, unsigned long cap)
{
    unsigned long n = 0;
    const char *p = CSOS_DESKTOP_DIR;
    unsigned long l = strlen(p);

    if (l + 1 + strlen(name) + 1 > cap)
        return -1;
    while (n < l)
        out[n++] = *p++;
    if (n == 0 || out[n - 1] != '/')
        out[n++] = '/';
    while (*name != '\0')
        out[n++] = *name++;
    out[n] = '\0';
    return 0;
}

static void desk_unique_name(const char *base, char *out, unsigned long cap)
{
    const char *dot = NULL;
    unsigned long blen = strlen(base);
    unsigned long ext_len = 0;
    const char *i;
    int seq;

    for (i = base; *i != '\0'; i++)
    {
        if (*i == '.')
            dot = i;
    }
    if (dot != NULL)
        ext_len = (unsigned long)strlen(dot);
    for (seq = 1; seq < 1000; seq++)
    {
        char suffix[16];
        unsigned long sn = 0;
        unsigned long pos = 0;
        char path[256];
        struct stat st;
        int v = seq;

        if (seq == 1)
            suffix[sn++] = '\0';
        else
        {
            suffix[sn++] = ' ';
            suffix[sn++] = '(';
            {
                char rev[12];
                int rn = 0;

                while (v > 0)
                {
                    rev[rn++] = (char)('0' + v % 10);
                    v /= 10;
                }
                while (rn > 0)
                    suffix[sn++] = rev[--rn];
            }
            suffix[sn++] = ')';
            suffix[sn++] = '\0';
        }
        {
            unsigned long base_len = blen - ext_len;

            unsigned long k = 0;

            for (pos = 0; pos < base_len && pos + sn < cap; pos++)
                out[pos] = base[pos];
            if (seq != 1)
            {
                while (k + 1 < sn && pos + 1 < cap)
                    out[pos++] = suffix[k++];
            }
            for (k = 0; k < ext_len && pos + 1 < cap; k++)
                out[pos++] = dot[k];
            out[pos] = '\0';
        }
        if (desk_make_path(out, path, sizeof(path)) != 0)
            continue;
        if (stat(path, &st) != 0)
            return;
    }
}

int desktop_new_item(int kind)
{
    const char *base = comp_tr(kind == DESK_KIND_FOLDER ? STR_DEFAULT_FOLDER
                                                       : STR_DEFAULT_TEXTFILE);
    char name[DESK_NAME_MAX];
    char path[256];
    int idx;

    if (kind != DESK_KIND_FOLDER && kind != DESK_KIND_FILE)
        return 0;
    if (mkdir(CSOS_DESKTOP_DIR, 0755) != 0 && errno != EEXIST)
    {
        log_failure("COMP", "desktop mkdir %s failed errno=%d\n",
                    CSOS_DESKTOP_DIR, errno);
        return 0;
    }
    desk_unique_name(base, name, sizeof(name));
    if (desk_make_path(name, path, sizeof(path)) != 0)
        return 0;
    if (kind == DESK_KIND_FOLDER)
    {
        if (mkdir(path, 0755) != 0)
        {
            log_failure("COMP", "desktop new folder failed errno=%d\n", errno);
            return 0;
        }
    }
    else
    {
        int fd = open(path, O_WRONLY | O_CREAT | O_TRUNC, 0644);

        if (fd < 0)
        {
            log_failure("COMP", "desktop new file failed errno=%d\n", errno);
            return 0;
        }
        close(fd);
    }
    desk_clear_selection();
    desk_load_items();
    desk_layout(1);
    idx = desk_find_dynamic(name);
    if (idx >= 0)
        desktop_select_one(idx);
    log_success("COMP", "desktop new %s\n", name);
    return 1;
}

int desktop_delete_item(int n)
{
    char path[256];
    int is_dir;

    if (n < 0 || n >= g_count || g_items[n].kind == DESK_KIND_APP)
        return 0;
    is_dir = g_items[n].kind == DESK_KIND_FOLDER;
    if (desk_make_path(g_items[n].name, path, sizeof(path)) != 0)
        return 0;
    if ((is_dir ? rmdir(path) : unlink(path)) != 0)
    {
        log_failure("COMP", "desktop delete %s failed errno=%d\n", path,
                    errno);
        return 0;
    }
    log_success("COMP", "desktop deleted %s\n", path);
    desktop_reload();
    return 1;
}

int desktop_rename_begin(int n)
{
    if (!g_show_icons || n < 0 || n >= g_count ||
        g_items[n].kind == DESK_KIND_APP)
        return 0;
    strncpy(g_rename_buf, g_items[n].name, sizeof(g_rename_buf) - 1);
    g_rename_buf[sizeof(g_rename_buf) - 1] = '\0';
    g_rename_len = (int)strlen(g_rename_buf);
    g_rename_idx = n;
    g_rename_active = 1;
    g_rename_shift = 0;
    return 1;
}

int desktop_rename_active(void)
{
    return g_rename_active;
}

int desktop_rename_active_for(int n)
{
    return g_rename_active && g_rename_idx == n;
}

const char *desktop_rename_text(void)
{
    return g_rename_buf;
}

int desktop_rename_len(void)
{
    return g_rename_len;
}

int desktop_rename_commit(void)
{
    char oldpath[256];
    char newpath[256];
    char oldname[DESK_NAME_MAX];
    char newname[DESK_NAME_MAX];
    int idx;
    int i;
    int ok = 1;

    if (!g_rename_active)
        return 0;
    g_rename_active = 0;
    if (g_rename_idx < 0 || g_rename_idx >= g_count ||
        g_items[g_rename_idx].kind == DESK_KIND_APP)
    {
        g_rename_idx = -1;
        return 1;
    }
    g_rename_buf[g_rename_len] = '\0';
    strncpy(oldname, g_items[g_rename_idx].name, sizeof(oldname) - 1);
    oldname[sizeof(oldname) - 1] = '\0';
    strncpy(newname, g_rename_buf, sizeof(newname) - 1);
    newname[sizeof(newname) - 1] = '\0';
    if (newname[0] == '\0' || strcmp(newname, ".") == 0 ||
        strcmp(newname, "..") == 0)
        ok = 0;
    for (i = 0; newname[i] != '\0'; i++)
    {
        if (newname[i] == '/')
            ok = 0;
    }
    if (!ok || strcmp(newname, oldname) == 0)
    {
        g_rename_idx = -1;
        return 1;
    }
    if (desk_make_path(oldname, oldpath, sizeof(oldpath)) != 0 ||
        desk_make_path(newname, newpath, sizeof(newpath)) != 0)
    {
        g_rename_idx = -1;
        return 1;
    }
    {
        struct stat st;

        if (stat(newpath, &st) == 0 || rename(oldpath, newpath) != 0)
        {
            log_failure("COMP", "desktop rename %s failed errno=%d\n", oldname,
                        errno);
            g_rename_idx = -1;
            return 1;
        }
    }
    desk_clear_selection();
    desk_load_items();
    desk_layout(1);
    idx = desk_find_dynamic(newname);
    if (idx >= 0)
        desktop_select_one(idx);
    log_success("COMP", "desktop renamed %s -> %s\n", oldname, newname);
    g_rename_idx = -1;
    return 1;
}

void desktop_rename_cancel(void)
{
    if (!g_rename_active)
        return;
    g_rename_active = 0;
    g_rename_idx = -1;
}

int desktop_rename_key(uint16_t code, int value)
{
    char ch;

    if (!g_rename_active)
        return 0;
    if (code == INPUT_KEY_LEFTSHIFT || code == INPUT_KEY_RIGHTSHIFT)
    {
        g_rename_shift = value ? 1 : 0;
        return 1;
    }
    if (value != INPUT_KEY_PRESS)
        return 1;
    if (code == INPUT_KEY_ESC)
    {
        desktop_rename_cancel();
        return 1;
    }
    if (code == INPUT_KEY_ENTER)
    {
        (void)desktop_rename_commit();
        return 1;
    }
    if (code == INPUT_KEY_BACKSPACE)
    {
        if (g_rename_len > 0)
        {
            g_rename_len--;
            while (g_rename_len > 0 &&
                   ((unsigned char)g_rename_buf[g_rename_len] & 0xC0) == 0x80)
                g_rename_len--;
        }
        g_rename_buf[g_rename_len] = '\0';
        return 1;
    }
    if (code == INPUT_KEY_DELETE)
        return 1;
    ch = input_key_to_ascii_shift(code, g_rename_shift);
    if (ch >= 0x20 && ch <= 0x7E &&
        g_rename_len + 1 < (int)sizeof(g_rename_buf))
    {
        g_rename_buf[g_rename_len++] = ch;
        g_rename_buf[g_rename_len] = '\0';
    }
    return 1;
}

int desktop_rename_text_cp(uint32_t cp)
{
    char tmp[4];
    unsigned long nb;
    unsigned long i;

    if (!g_rename_active || cp < 0x20u || cp == 0x7Fu)
        return 0;
    nb = input_utf8_encode(cp, tmp);
    if (g_rename_len + (int)nb >= (int)sizeof(g_rename_buf))
        return 0;
    for (i = 0; i < nb; i++)
        g_rename_buf[g_rename_len++] = tmp[i];
    g_rename_buf[g_rename_len] = '\0';
    return 1;
}

int desktop_get_icon_size(void)
{
    return g_view_size;
}

int desktop_get_sort(void)
{
    return g_sort_mode;
}

int desktop_get_auto_arrange(void)
{
    return g_auto_arrange;
}

int desktop_get_align_grid(void)
{
    return g_align_grid;
}

int desktop_get_show_icons(void)
{
    return g_show_icons;
}

void desktop_set_icon_size(int size)
{
    if (size < DESK_SIZE_LARGE || size > DESK_SIZE_SMALL)
        return;
    if (size == g_view_size)
        return;
    g_view_size = size;
    desk_layout(1);
    if (g_rename_active)
        desktop_rename_cancel();
}

void desktop_set_sort(int sort)
{
    if (sort < DESK_SORT_NAME || sort > DESK_SORT_DATE)
        return;
    if (sort == g_sort_mode)
        return;
    g_sort_mode = sort;
    desk_clear_selection();
    desk_sort_items();
    desk_layout(1);
    if (g_rename_active)
        desktop_rename_cancel();
}

void desktop_toggle_auto_arrange(void)
{
    g_auto_arrange = g_auto_arrange ? 0 : 1;
    if (g_auto_arrange)
        desk_layout(1);
    if (g_rename_active)
        desktop_rename_cancel();
}

void desktop_toggle_align_grid(void)
{
    int i;

    g_align_grid = g_align_grid ? 0 : 1;
    if (g_align_grid)
    {
        for (i = 0; i < g_count; i++)
            desk_snap_item(&g_items[i]);
    }
    if (g_rename_active)
        desktop_rename_cancel();
}

void desktop_toggle_show_icons(void)
{
    g_show_icons = g_show_icons ? 0 : 1;
    if (!g_show_icons)
    {
        desk_clear_selection();
        desktop_rename_cancel();
        g_drag_active = 0;
    }
    else
    {
        desk_layout(0);
    }
}
