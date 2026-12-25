#include "comp.h"
#include "desktop.h"
#include "desk_icon.h"
#include "i18n.h"
#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#include <dirent.h>
#include <fcntl.h>
#include <sys/stat.h>
#include <system_defs.h>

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

cs_desktop_icons_t g_desktop_icons;

static int desk_scale(void)
{
    return g_scale < 1 ? 1 : (int)g_scale;
}

static uint32_t desk_work_h(void)
{
    uint32_t bh = taskbar_h();

    return g_height > bh ? g_height - bh : g_height;
}

static void desk_bounds(cs_desktop_icons_t *self, uint32_t *cell_w, uint32_t *cell_h, uint32_t *step_x,
                        uint32_t *step_y, uint32_t *origin_x,
                        uint32_t *origin_y)
{
    const cs_desk_icon_style_t *st = &g_desk_styles[self->view_size];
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

static void desk_clamp_item(cs_desktop_icons_t *self, desk_item_t *it)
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

    desk_bounds(self, &cw, &ch, &sx, &sy, &ox, &oy);
    maxx = g_width > cw ? (int32_t)(g_width - cw) : 0;
    maxy = wh > ch ? (int32_t)(wh - ch) : 0;
    it->x = clamp_i32(it->x, maxx);
    it->y = clamp_i32(it->y, maxy);
}

static void desk_snap_item(cs_desktop_icons_t *self, desk_item_t *it)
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

    desk_bounds(self, &cw, &ch, &sx, &sy, &ox, &oy);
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

static void desk_layout(cs_desktop_icons_t *self, int reset)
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

    desk_bounds(self, &cw, &ch, &sx, &sy, &ox, &oy);
    rows = sy != 0 ? (wh > oy ? (wh - oy) / sy : 0) : 0;
    if (rows < 1)
        rows = 1;
    for (i = 0; i < self->count; i++)
    {
        if (reset || self->auto_arrange)
        {
            uint32_t col = (uint32_t)i / rows;
            uint32_t row = (uint32_t)i % rows;

            self->items[i].x = (int32_t)(ox + col * sx);
            self->items[i].y = (int32_t)(oy + row * sy);
        }
        desk_clamp_item(self, &self->items[i]);
    }
}

static void desk_clear_selection(cs_desktop_icons_t *self)
{
    memset(self->selected, 0, sizeof(self->selected));
    self->selected_index = -1;
}

static const char *desk_sort_key(const desk_item_t *it)
{
    if (it->kind == DESK_KIND_APP)
    {
        const char *app = desk_item_app(it);

        if (app != NULL)
            return app;
    }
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

static int desk_item_less(cs_desktop_icons_t *self, const desk_item_t *a, const desk_item_t *b)
{
    int c;

    if (self->sort_mode == DESK_SORT_SIZE)
    {
        if (a->size != b->size)
            return a->size > b->size;
    }
    else if (self->sort_mode == DESK_SORT_TYPE)
    {
        int ra = desk_kind_rank(a);
        int rb = desk_kind_rank(b);

        if (ra != rb)
            return ra < rb;
    }
    else if (self->sort_mode == DESK_SORT_DATE)
    {
        if (a->mtime != b->mtime)
            return a->mtime > b->mtime;
    }
    c = desk_name_cmp(desk_sort_key(a), desk_sort_key(b));
    return c < 0;
}

static void desk_sort_items(cs_desktop_icons_t *self)
{
    int i;
    int j;

    for (i = 1; i < self->count; i++)
    {
        desk_item_t key = self->items[i];

        j = i - 1;
        while (j >= 0 && desk_item_less(self, &key, &self->items[j]))
        {
            self->items[j + 1] = self->items[j];
            j--;
        }
        self->items[j + 1] = key;
    }
}

static const char *desk_item_ops_app_label(const desk_item_t *self)
{
    if (self == NULL || self->app_icon == NULL)
        return "";
    return comp_tr((int)desk_icon_label_id(self->app_icon));
}

static const char *desk_item_ops_app_name(const desk_item_t *self)
{
    if (self == NULL || self->app_icon == NULL)
        return NULL;
    return desk_icon_app(self->app_icon);
}

static void desk_item_ops_app_open(const desk_item_t *self)
{
    if (self != NULL && self->app_icon != NULL)
        desk_icon_open(self->app_icon);
}

static const char *desk_item_ops_name_label(const desk_item_t *self)
{
    return self != NULL ? self->name : "";
}

static const char *desk_item_ops_no_app(const desk_item_t *self)
{
    (void)self;
    return NULL;
}

static void desk_item_ops_folder_open(const desk_item_t *self)
{
    if (self == NULL)
        return;
    if (spawn_busy(SPAWN_SLOT_EXPLORER, g_now_ms))
        return;
    log_success("COMP", "desktop open folder %s\n", self->name);
    spawn_explorer();
}

static void desk_item_ops_file_open(const desk_item_t *self)
{
    if (self == NULL)
        return;
    if (spawn_busy(SPAWN_SLOT_NOTEPAD, g_now_ms))
        return;
    log_success("COMP", "desktop open file %s\n", self->name);
    spawn_notepad();
}

static const desk_item_ops_t g_desk_item_app_ops = {
    .label = desk_item_ops_app_label,
    .app = desk_item_ops_app_name,
    .open = desk_item_ops_app_open,
};

static const desk_item_ops_t g_desk_item_folder_ops = {
    .label = desk_item_ops_name_label,
    .app = desk_item_ops_no_app,
    .open = desk_item_ops_folder_open,
};

static const desk_item_ops_t g_desk_item_file_ops = {
    .label = desk_item_ops_name_label,
    .app = desk_item_ops_no_app,
    .open = desk_item_ops_file_open,
};

const char *desk_item_label(const desk_item_t *self)
{
    if (self == NULL || self->ops == NULL || self->ops->label == NULL)
        return "";
    return self->ops->label(self);
}

const char *desk_item_app(const desk_item_t *self)
{
    if (self == NULL || self->ops == NULL || self->ops->app == NULL)
        return NULL;
    return self->ops->app(self);
}

void desk_item_open(const desk_item_t *self)
{
    if (self == NULL || self->ops == NULL || self->ops->open == NULL)
        return;
    self->ops->open(self);
}

static void desk_add_dynamic(cs_desktop_icons_t *self, const char *name, int is_dir, uint64_t size,
                             int64_t mtime)
{
    desk_item_t *it;

    if (self->count >= DESK_MAX_ITEMS || name == NULL || name[0] == '\0')
        return;
    if (name[0] == '.' &&
        (name[1] == '\0' || (name[1] == '.' && name[2] == '\0')))
        return;
    it = &self->items[self->count++];
    memset(it, 0, sizeof(*it));
    it->kind = is_dir ? DESK_KIND_FOLDER : DESK_KIND_FILE;
    it->app_icon = NULL;
    it->ops = is_dir ? &g_desk_item_folder_ops : &g_desk_item_file_ops;
    strncpy(it->name, name, sizeof(it->name) - 1);
    it->size = size;
    it->mtime = mtime;
}

static void desk_load_items(cs_desktop_icons_t *self)
{
    int i;
    DIR *d;
    struct dirent *de;

    self->count = 0;
    for (i = 0; i < desk_icon_count(); i++)
    {
        desk_item_t *it = &self->items[self->count++];
        const cs_desk_icon_t *icon = desk_icon_get(i);

        memset(it, 0, sizeof(*it));
        it->kind = DESK_KIND_APP;
        it->app_icon = icon;
        it->ops = &g_desk_item_app_ops;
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

            if (self->count >= DESK_MAX_ITEMS)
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
            desk_add_dynamic(self, de->d_name, S_ISDIR(st.st_mode) ? 1 : 0,
                             (uint64_t)st.st_size, (int64_t)st.st_mtime);
        }
        closedir(d);
    }
    desk_sort_items(self);
}

static int desk_find_dynamic(cs_desktop_icons_t *self, const char *name)
{
    int i;

    for (i = 0; i < self->count; i++)
    {
        if (self->items[i].kind != DESK_KIND_APP &&
            strcmp(self->items[i].name, name) == 0)
            return i;
    }
    return -1;
}

static void desktop_reload(cs_desktop_icons_t *self)
{
    desk_clear_selection(self);
    desk_load_items(self);
    desk_layout(self, 1);
}

static void desktop_refresh(cs_desktop_icons_t *self)
{
    desk_clear_selection(self);
    desk_load_items(self);
    desk_layout(self, 1);
}

static int desktop_icon_count(cs_desktop_icons_t *self)
{
    return self->show_icons ? self->count : 0;
}

static const cs_desk_icon_style_t *desktop_icon_style(cs_desktop_icons_t *self)
{
    return &g_desk_styles[self->view_size];
}

static void desktop_icon_rect(cs_desktop_icons_t *self, int n, comp_rect_t *r)
{
    const cs_desk_icon_style_t *st = &g_desk_styles[self->view_size];
    uint32_t s = (uint32_t)desk_scale();

    r->x = 0;
    r->y = 0;
    r->w = 0;
    r->h = 0;
    if (!self->show_icons || n < 0 || n >= self->count)
        return;
    r->x = (uint32_t)self->items[n].x;
    r->y = (uint32_t)self->items[n].y;
    r->w = st->cell_w * s;
    r->h = st->cell_h * s;
}

static int desktop_icon_at(cs_desktop_icons_t *self, uint32_t x, uint32_t y)
{
    int n;

    if (!self->show_icons)
        return -1;
    for (n = self->count - 1; n >= 0; n--)
    {
        comp_rect_t r;

        desktop_icon_rect(self, n, &r);
        if (r.w != 0 && r.h != 0 && x >= r.x && x < r.x + r.w && y >= r.y &&
            y < r.y + r.h)
            return n;
    }
    return -1;
}

static int desktop_icons_bbox(cs_desktop_icons_t *self, comp_rect_t *r)
{
    int i;
    int have = 0;
    uint32_t x0 = 0;
    uint32_t y0 = 0;
    uint32_t x1 = 0;
    uint32_t y1 = 0;

    if (!self->show_icons || self->count <= 0)
        return 0;
    for (i = 0; i < self->count; i++)
    {
        comp_rect_t ir;

        desktop_icon_rect(self, i, &ir);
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
    if (self->renaming && self->rename_idx >= 0 && self->rename_idx < self->count)
    {
        comp_rect_t ir;
        uint32_t pad = (uint32_t)(128 * desk_scale());

        desktop_icon_rect(self, self->rename_idx, &ir);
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

static int desktop_item_kind(cs_desktop_icons_t *self, int n)
{
    if (n < 0 || n >= self->count)
        return -1;
    return self->items[n].kind;
}

static int desktop_item_is_app(cs_desktop_icons_t *self, int n)
{
    return desktop_item_kind(self, n) == DESK_KIND_APP;
}

static const char *desktop_item_app(cs_desktop_icons_t *self, int n)
{
    if (n < 0 || n >= self->count)
        return NULL;
    return desk_item_app(&self->items[n]);
}

static const char *desktop_item_label(cs_desktop_icons_t *self, int n)
{
    if (n < 0 || n >= self->count)
        return "";
    return desk_item_label(&self->items[n]);
}

static int desktop_selected_count(cs_desktop_icons_t *self)
{
    int i;
    int n = 0;

    if (!self->show_icons)
        return 0;
    for (i = 0; i < self->count; i++)
        n += self->selected[i] ? 1 : 0;
    return n;
}

static bool desktop_is_selected(cs_desktop_icons_t *self, int n)
{
    if (!self->show_icons || n < 0 || n >= self->count)
        return false;
    return self->selected[n] != 0;
}

static void desktop_select_one(cs_desktop_icons_t *self, int n)
{
    desk_clear_selection(self);
    if (!self->show_icons || n < 0 || n >= self->count)
        return;
    self->selected[n] = 1;
    self->selected_index = n;
}

static int desktop_select_band(cs_desktop_icons_t *self, uint32_t x0, uint32_t y0, uint32_t x1, uint32_t y1)
{
    int i;
    int count = 0;
    uint32_t t;

    desk_clear_selection(self);
    if (!self->show_icons)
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
    for (i = 0; i < self->count; i++)
    {
        comp_rect_t r;

        desktop_icon_rect(self, i, &r);
        if (r.w == 0 || r.h == 0)
            continue;
        if (r.x < x1 && r.x + r.w > x0 && r.y < y1 && r.y + r.h > y0)
        {
            self->selected[i] = 1;
            self->selected_index = i;
            count++;
        }
    }
    return count;
}

static bool desktop_drag_active(cs_desktop_icons_t *self)
{
    return self->dragging != 0;
}

static int desktop_drag_start(cs_desktop_icons_t *self, int anchor, uint32_t mx, uint32_t my)
{
    int i;
    int any = 0;

    if (!self->show_icons || self->auto_arrange || anchor < 0 || anchor >= self->count)
        return 0;
    if (!self->selected[anchor])
        desktop_select_one(self, anchor);
    if (desktop_selected_count(self) <= 0)
        return 0;
    self->dragging = 1;
    self->drag_mx0 = (int32_t)mx;
    self->drag_my0 = (int32_t)my;
    for (i = 0; i < self->count; i++)
    {
        self->drag_x0[i] = self->items[i].x;
        self->drag_y0[i] = self->items[i].y;
        if (self->selected[i])
            any = 1;
    }
    if (!any)
    {
        self->dragging = 0;
        return 0;
    }
    return 1;
}

static int desktop_drag_move(cs_desktop_icons_t *self, uint32_t mx, uint32_t my)
{
    int i;
    int changed = 0;
    int32_t dx;
    int32_t dy;

    if (!self->dragging)
        return 0;
    dx = (int32_t)mx - self->drag_mx0;
    dy = (int32_t)my - self->drag_my0;
    for (i = 0; i < self->count; i++)
    {
        int32_t nx;
        int32_t ny;

        if (!self->selected[i])
            continue;
        nx = self->drag_x0[i] + dx;
        ny = self->drag_y0[i] + dy;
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

            desk_bounds(self, &cw, &ch, &sx, &sy, &ox, &oy);
            maxx = g_width > cw ? (int32_t)(g_width - cw) : 0;
            maxy = wh > ch ? (int32_t)(wh - ch) : 0;
            nx = clamp_i32(nx, maxx);
            ny = clamp_i32(ny, maxy);
        }
        if (nx != self->items[i].x || ny != self->items[i].y)
        {
            self->items[i].x = nx;
            self->items[i].y = ny;
            changed = 1;
        }
    }
    return changed;
}

static void desktop_drag_end(cs_desktop_icons_t *self)
{
    int i;

    if (!self->dragging)
        return;
    self->dragging = 0;
    if (self->align_grid)
    {
        for (i = 0; i < self->count; i++)
        {
            if (self->selected[i])
                desk_snap_item(self, &self->items[i]);
        }
    }
    desk_layout(self, 0);
}

static void desktop_open_item(cs_desktop_icons_t *self, int n)
{
    if (n < 0 || n >= self->count)
        return;
    desk_item_open(&self->items[n]);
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

static int desktop_new_item(cs_desktop_icons_t *self, int kind)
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
    desk_clear_selection(self);
    desk_load_items(self);
    desk_layout(self, 1);
    idx = desk_find_dynamic(self, name);
    if (idx >= 0)
        desktop_select_one(self, idx);
    log_success("COMP", "desktop new %s\n", name);
    return 1;
}

static int desktop_delete_item(cs_desktop_icons_t *self, int n)
{
    char path[256];
    int is_dir;

    if (n < 0 || n >= self->count || self->items[n].kind == DESK_KIND_APP)
        return 0;
    is_dir = self->items[n].kind == DESK_KIND_FOLDER;
    if (desk_make_path(self->items[n].name, path, sizeof(path)) != 0)
        return 0;
    if ((is_dir ? rmdir(path) : unlink(path)) != 0)
    {
        log_failure("COMP", "desktop delete %s failed errno=%d\n", path,
                    errno);
        return 0;
    }
    log_success("COMP", "desktop deleted %s\n", path);
    desktop_reload(self);
    return 1;
}

static int desktop_rename_begin(cs_desktop_icons_t *self, int n)
{
    if (!self->show_icons || n < 0 || n >= self->count ||
        self->items[n].kind == DESK_KIND_APP)
        return 0;
    strncpy(self->rename_buf, self->items[n].name, sizeof(self->rename_buf) - 1);
    self->rename_buf[sizeof(self->rename_buf) - 1] = '\0';
    self->rename_buf_len = (int)strlen(self->rename_buf);
    self->rename_idx = n;
    self->renaming = 1;
    self->rename_shift = 0;
    return 1;
}

static int desktop_rename_active(cs_desktop_icons_t *self)
{
    return self->renaming;
}

static int desktop_rename_active_for(cs_desktop_icons_t *self, int n)
{
    return self->renaming && self->rename_idx == n;
}

static const char *desktop_rename_text(cs_desktop_icons_t *self)
{
    return self->rename_buf;
}

static int desktop_rename_len(cs_desktop_icons_t *self)
{
    return self->rename_buf_len;
}

static int desktop_rename_commit(cs_desktop_icons_t *self)
{
    char oldpath[256];
    char newpath[256];
    char oldname[DESK_NAME_MAX];
    char newname[DESK_NAME_MAX];
    int idx;
    int i;
    int ok = 1;

    if (!self->renaming)
        return 0;
    self->renaming = 0;
    if (self->rename_idx < 0 || self->rename_idx >= self->count ||
        self->items[self->rename_idx].kind == DESK_KIND_APP)
    {
        self->rename_idx = -1;
        return 1;
    }
    self->rename_buf[self->rename_buf_len] = '\0';
    strncpy(oldname, self->items[self->rename_idx].name, sizeof(oldname) - 1);
    oldname[sizeof(oldname) - 1] = '\0';
    strncpy(newname, self->rename_buf, sizeof(newname) - 1);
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
        self->rename_idx = -1;
        return 1;
    }
    if (desk_make_path(oldname, oldpath, sizeof(oldpath)) != 0 ||
        desk_make_path(newname, newpath, sizeof(newpath)) != 0)
    {
        self->rename_idx = -1;
        return 1;
    }
    {
        struct stat st;

        if (stat(newpath, &st) == 0 || rename(oldpath, newpath) != 0)
        {
            log_failure("COMP", "desktop rename %s failed errno=%d\n", oldname,
                        errno);
            self->rename_idx = -1;
            return 1;
        }
    }
    desk_clear_selection(self);
    desk_load_items(self);
    desk_layout(self, 1);
    idx = desk_find_dynamic(self, newname);
    if (idx >= 0)
        desktop_select_one(self, idx);
    log_success("COMP", "desktop renamed %s -> %s\n", oldname, newname);
    self->rename_idx = -1;
    return 1;
}

static void desktop_rename_cancel(cs_desktop_icons_t *self)
{
    if (!self->renaming)
        return;
    self->renaming = 0;
    self->rename_idx = -1;
}

static int desktop_rename_key(cs_desktop_icons_t *self, uint16_t code, int value)
{
    char ch;

    if (!self->renaming)
        return 0;
    if (code == INPUT_KEY_LEFTSHIFT || code == INPUT_KEY_RIGHTSHIFT)
    {
        self->rename_shift = value ? 1 : 0;
        return 1;
    }
    if (value != INPUT_KEY_PRESS)
        return 1;
    if (code == INPUT_KEY_ESC)
    {
        desktop_rename_cancel(self);
        return 1;
    }
    if (code == INPUT_KEY_ENTER)
    {
        (void)desktop_rename_commit(self);
        return 1;
    }
    if (code == INPUT_KEY_BACKSPACE)
    {
        if (self->rename_buf_len > 0)
        {
            self->rename_buf_len--;
            while (self->rename_buf_len > 0 &&
                   ((unsigned char)self->rename_buf[self->rename_buf_len] & 0xC0) == 0x80)
                self->rename_buf_len--;
        }
        self->rename_buf[self->rename_buf_len] = '\0';
        return 1;
    }
    if (code == INPUT_KEY_DELETE)
        return 1;
    ch = input_key_to_ascii_shift(code, self->rename_shift);
    if (ch >= 0x20 && ch <= 0x7E &&
        self->rename_buf_len + 1 < (int)sizeof(self->rename_buf))
    {
        self->rename_buf[self->rename_buf_len++] = ch;
        self->rename_buf[self->rename_buf_len] = '\0';
    }
    return 1;
}

static int desktop_rename_text_cp(cs_desktop_icons_t *self, uint32_t cp)
{
    char tmp[4];
    unsigned long nb;
    unsigned long i;

    if (!self->renaming || cp < 0x20u || cp == 0x7Fu)
        return 0;
    nb = input_utf8_encode(cp, tmp);
    if (self->rename_buf_len + (int)nb >= (int)sizeof(self->rename_buf))
        return 0;
    for (i = 0; i < nb; i++)
        self->rename_buf[self->rename_buf_len++] = tmp[i];
    self->rename_buf[self->rename_buf_len] = '\0';
    return 1;
}

static int desktop_get_icon_size(cs_desktop_icons_t *self)
{
    return self->view_size;
}

static int desktop_get_sort(cs_desktop_icons_t *self)
{
    return self->sort_mode;
}

static int desktop_get_auto_arrange(cs_desktop_icons_t *self)
{
    return self->auto_arrange;
}

static int desktop_get_align_grid(cs_desktop_icons_t *self)
{
    return self->align_grid;
}

static int desktop_get_show_icons(cs_desktop_icons_t *self)
{
    return self->show_icons;
}

static void desktop_set_icon_size(cs_desktop_icons_t *self, int size)
{
    if (size < DESK_SIZE_LARGE || size > DESK_SIZE_SMALL)
        return;
    if (size == self->view_size)
        return;
    self->view_size = size;
    desk_layout(self, 1);
    if (self->renaming)
        desktop_rename_cancel(self);
}

static void desktop_set_sort(cs_desktop_icons_t *self, int sort)
{
    if (sort < DESK_SORT_NAME || sort > DESK_SORT_DATE)
        return;
    if (sort == self->sort_mode)
        return;
    self->sort_mode = sort;
    desk_clear_selection(self);
    desk_sort_items(self);
    desk_layout(self, 1);
    if (self->renaming)
        desktop_rename_cancel(self);
}

static void desktop_toggle_auto_arrange(cs_desktop_icons_t *self)
{
    self->auto_arrange = self->auto_arrange ? 0 : 1;
    if (self->auto_arrange)
        desk_layout(self, 1);
    if (self->renaming)
        desktop_rename_cancel(self);
}

static void desktop_toggle_align_grid(cs_desktop_icons_t *self)
{
    int i;

    self->align_grid = self->align_grid ? 0 : 1;
    if (self->align_grid)
    {
        for (i = 0; i < self->count; i++)
            desk_snap_item(self, &self->items[i]);
    }
    if (self->renaming)
        desktop_rename_cancel(self);
}

static void desktop_toggle_show_icons(cs_desktop_icons_t *self)
{
    self->show_icons = self->show_icons ? 0 : 1;
    if (!self->show_icons)
    {
        desk_clear_selection(self);
        desktop_rename_cancel(self);
        self->dragging = 0;
    }
    else
    {
        desk_layout(self, 0);
    }
}

void cs_desktop_icons_init(void)
{
    cs_desktop_icons_t *self = &g_desktop_icons;

    memset(self, 0, sizeof(*self));
    self->view_size = DESK_SIZE_MEDIUM;
    self->sort_mode = DESK_SORT_NAME;
    self->auto_arrange = 0;
    self->align_grid = 1;
    self->show_icons = 1;
    self->selected_index = -1;
    self->rename_idx = -1;

    self->reload = desktop_reload;
    self->refresh = desktop_refresh;
    self->icon_count = desktop_icon_count;
    self->icon_style = desktop_icon_style;
    self->icon_rect = desktop_icon_rect;
    self->icon_at = desktop_icon_at;
    self->icons_bbox = desktop_icons_bbox;
    self->item_kind = desktop_item_kind;
    self->item_is_app = desktop_item_is_app;
    self->item_app = desktop_item_app;
    self->item_label = desktop_item_label;
    self->selected_count = desktop_selected_count;
    self->is_selected = desktop_is_selected;
    self->select_one = desktop_select_one;
    self->clear_selection = desk_clear_selection;
    self->select_band = desktop_select_band;
    self->drag_active = desktop_drag_active;
    self->drag_start = desktop_drag_start;
    self->drag_move = desktop_drag_move;
    self->drag_end = desktop_drag_end;
    self->open_item = desktop_open_item;
    self->new_item = desktop_new_item;
    self->delete_item = desktop_delete_item;
    self->rename_begin = desktop_rename_begin;
    self->rename_active = desktop_rename_active;
    self->rename_active_for = desktop_rename_active_for;
    self->rename_text = desktop_rename_text;
    self->rename_len = desktop_rename_len;
    self->rename_key = desktop_rename_key;
    self->rename_text_cp = desktop_rename_text_cp;
    self->rename_commit = desktop_rename_commit;
    self->rename_cancel = desktop_rename_cancel;
    self->get_icon_size = desktop_get_icon_size;
    self->get_sort = desktop_get_sort;
    self->get_auto_arrange = desktop_get_auto_arrange;
    self->get_align_grid = desktop_get_align_grid;
    self->get_show_icons = desktop_get_show_icons;
    self->set_icon_size = desktop_set_icon_size;
    self->set_sort = desktop_set_sort;
    self->toggle_auto_arrange = desktop_toggle_auto_arrange;
    self->toggle_align_grid = desktop_toggle_align_grid;
    self->toggle_show_icons = desktop_toggle_show_icons;

    desktop_reload(self);
}
