#ifndef CSOS_COMP_INNER_H
#define CSOS_COMP_INNER_H

#include <stdint.h>
#include <stddef.h>
#include <stdbool.h>
#include <unistd.h>
#include <errno.h>
#include <input.h>
#include <comp_ipc.h>
#include <widgets/button.h>
#include "desk_icon.h"

/* Windows 11 深色风格调色板 */
#define COMP_BG_RGB 0x001A1A1Au
#define COMP_FG_RGB 0x00F3F3F3u
#define COMP_DIM_FG 0x00A0A0A0u
#define COMP_TITLE_ACTIVE 0x00202020u
#define COMP_TITLE_IDLE 0x00262626u
#define COMP_WIN_BORDER_ACTIVE 0x00454545u
#define COMP_WIN_BORDER_IDLE 0x00343434u
#define COMP_ACCENT 0x0060CDFFu
#define COMP_ACCENT_DIM 0x002D5A7Bu

#define COMP_BORDER 1

/* 圆角窗口：四个角用 bit 掩码选择（用于标题栏只圆上角、正文只圆下角） */
#define COMP_ROUND_TL 0x01u
#define COMP_ROUND_TR 0x02u
#define COMP_ROUND_BR 0x04u
#define COMP_ROUND_BL 0x08u
#define COMP_ROUND_TOP (COMP_ROUND_TL | COMP_ROUND_TR)
#define COMP_ROUND_BOTTOM (COMP_ROUND_BL | COMP_ROUND_BR)
#define COMP_ROUND_ALL 0x0Fu
#define COMP_WIN_RADIUS 8u

typedef struct cs_window cs_window_t;
typedef struct cs_desktop cs_desktop_t;

/* 窗口 */
struct cs_window
{
    bool focused;
    comp_rect_t frame; /* 窗体外边框 */
    comp_rect_t win;   /* 客户区 */
    char title[32];
    unsigned long seq;     /* 建窗序号 */
    cs_desktop_t *desktop; /* 所属桌面/窗口管理器 */
    bool minimized;        /* 最小化 */
    bool maximized;        /* 最大化 */
    comp_rect_t restore;
    int cmdfd; /* C→S 读端（私有对） */
    int evtfd; /* S→C 写端（私有对） */
    comp_reader_t cmdr;
    bool established; /* 私有 cmd 上收到过完整帧 */
    int eof_grace;    /* 未建立期的 EOF 计数 */
    bool cursor_sent; /* 光标已同步 */
    uint32_t sent_cx;
    uint32_t sent_cy;
    uint8_t cursor_hint; /* 客户端声明形状；0xFF=未声明（默认箭头） */
    cs_window_t *tnext;  /* 创建顺序链表（任务栏用） */
    cs_window_t *tprev;
    uint32_t *buf;           /* 后备像素，客户区坐标，bw*bh 个 u32 */
    uint32_t bw;             /* 后备宽（像素，应 == win.w） */
    uint32_t bh;             /* 后备高（像素，应 == win.h） */
    comp_rect_t dirty;       /* 脏包围盒（客户区坐标），dirty_valid 时有效 */
    bool dirty_valid;        /* 有未合成的脏区 */
    bool frame_open;         /* 收到了 FRAME_BEGIN，尚未收到 FRAME_END */
    bool has_content;        /* 收到过第一笔客户绘制，可合成 */
    bool damage_shown;       /* 本轮 present 已上屏脏区，待发 FRAME_DONE */
    bool geom_pending;       /* 挪动/缩放后待补发的 WIN_GEOM（非阻塞，可合并） */
    bool expose_pending;     /* 缩放后待补发的 EXPOSE */
    unsigned long dirty_seq; /* 累脏单调序号 */
    unsigned long shown_seq; /* 已上屏到的 dirty_seq */
    unsigned long acked_seq; /* 已确认到的 dirty_seq */

    void (*sync_client_geometry)(cs_window_t *self);
    int (*sync_buffer)(cs_window_t *self);
    void (*destroy)(cs_window_t *self, const char *why);
    int (*focus_raise)(cs_window_t *self);
    int (*move_to)(cs_window_t *self, int nx, int ny);
    int (*resize_to)(cs_window_t *self, int mode, uint32_t cx, uint32_t cy);
    void (*minimize)(cs_window_t *self);
    void (*toggle_maximize)(cs_window_t *self);
    void (*add_dirty_rect)(cs_window_t *self, uint32_t x, uint32_t y,
                           uint32_t width, uint32_t height);
    void (*request_close)(cs_window_t *self);

    int (*send_event)(cs_window_t *self, uint16_t type, const void *payload,
                      unsigned long len);
    int (*forward_input)(cs_window_t *self, const input_event_t *events,
                         long count);
    int (*send_cursor)(cs_window_t *self);
    int (*send_geometry)(cs_window_t *self);
    int (*send_geometry_moved)(cs_window_t *self);
    void (*send_focus)(cs_window_t *self, uint32_t on);

    void (*paint)(cs_window_t *self);
    void (*paint_caption)(cs_window_t *self);
    int (*hit_test)(cs_window_t *self, uint32_t x, uint32_t y);
    int (*caption_at)(cs_window_t *self, uint32_t x, uint32_t y);
};

#define SPAWN_SLOT_EXPLORER 0
#define SPAWN_SLOT_TERMINAL 1
#define SPAWN_SLOT_SETTINGS 2
#define SPAWN_SLOT_NOTEPAD 3
#define SPAWN_SLOT_N 4
#define SPAWN_TIMEOUT_MS 4000u

/* ---- 桌面（配置 / 壁纸 / 图标）数据结构 ---- */
#define DESK_MAX_ITEMS 64
#define DESK_NAME_MAX 64
#define DESKTOP_BG_PATH_MAX 256

enum
{
    DESK_KIND_APP = 0,
    DESK_KIND_FOLDER,
    DESK_KIND_FILE
};

enum
{
    DESK_SORT_NAME = 0,
    DESK_SORT_SIZE,
    DESK_SORT_TYPE,
    DESK_SORT_DATE
};

enum
{
    DESK_SIZE_LARGE = 0,
    DESK_SIZE_MEDIUM = 1,
    DESK_SIZE_SMALL = 2
};

typedef enum desktop_bg_mode
{
    DESKTOP_BG_MODE_NONE = 0,
    DESKTOP_BG_MODE_COVER = 1
} desktop_bg_mode_t;

typedef struct desk_item desk_item_t;

typedef struct desk_item_ops
{
    const char *(*label)(const desk_item_t *self);
    const char *(*app)(const desk_item_t *self);
    void (*open)(const desk_item_t *self);
} desk_item_ops_t;

struct desk_item
{
    uint8_t kind;                   /* DESK_KIND_* */
    const cs_desk_icon_t *app_icon; /* 内置应用图标对象；非应用为 NULL */
    const desk_item_ops_t *ops;     /* 按类型分派的行为方法表 */
    char name[DESK_NAME_MAX];
    uint64_t size;
    int64_t mtime;
    int32_t x;
    int32_t y;
};

/* 桌面应用图标规格 */
typedef struct cs_desk_icon_style
{
    uint32_t cell_w;
    uint32_t cell_h;
    uint32_t glyph_w;
    uint32_t glyph_h;
    uint32_t label_gap;
    uint32_t font_w;
    uint32_t font_h;
    uint32_t origin_x;
    uint32_t origin_y;
    uint32_t gap_x;
    uint32_t gap_y;
    uint32_t sel_bg;
    uint32_t label_fg;
    uint32_t label_sel_fg;
} cs_desk_icon_style_t;

/* 桌面图标项对象方法 */
const char *desk_item_label(const desk_item_t *self);
const char *desk_item_app(const desk_item_t *self);
void desk_item_open(const desk_item_t *self);

/* 桌面管理器 */
struct cs_desktop
{
    /* 窗口创建顺序链表与 z 序数组 */
    cs_window_t *window_head;
    cs_window_t *window_tail;
    cs_window_t **z_order;
    int z_capacity;
    int window_count;
    unsigned long window_sequence;
    cs_window_t *focused_window;

    /* 鼠标交互状态 */
    uint32_t mouse_buttons;
    cs_window_t *drag_window;
    cs_window_t *button_window;
    int button_id;
    cs_window_t *resize_window;
    int resize_mode;
    int drag_offset_x;
    int drag_offset_y;

    /* 应用启动闸门与输入时间 */
    bool settings_armed;
    int spawn_pending;
    uint64_t spawn_deadline[SPAWN_SLOT_N];
    uint64_t now_ms;

    /* 诊断、布局代际与当前绘制窗口 */
    unsigned long event_drops;
    unsigned long layout_generation;
    cs_window_t *current_window;

    /* 桌面配置与壁纸状态 */
    char background[DESKTOP_BG_PATH_MAX];
    desktop_bg_mode_t background_mode;
    uint32_t *bg_pixels;
    uint32_t bg_width;
    uint32_t bg_height;

    /* 桌面图标状态 */
    desk_item_t items[DESK_MAX_ITEMS];
    int count;
    uint8_t selected[DESK_MAX_ITEMS];
    int selected_index;

    int view_size;
    int sort_mode;
    int auto_arrange;
    int align_grid;
    int show_icons;

    int dragging;
    int32_t drag_mx0;
    int32_t drag_my0;
    int32_t drag_x0[DESK_MAX_ITEMS];
    int32_t drag_y0[DESK_MAX_ITEMS];

    int renaming;
    int rename_idx;
    char rename_buf[DESK_NAME_MAX];
    int rename_buf_len;
    int rename_shift;

    cs_window_t *(*new_window)(cs_desktop_t *self);
    cs_window_t *(*first_window)(cs_desktop_t *self);
    cs_window_t *(*next_window)(cs_desktop_t *self, cs_window_t *window);
    void (*unlink_z)(cs_desktop_t *self, cs_window_t *window);
    cs_window_t *(*by_sequence)(cs_desktop_t *self, unsigned long sequence);
    int (*focus_raise)(cs_desktop_t *self, cs_window_t *window);
    void (*refocus_top)(cs_desktop_t *self);
    cs_window_t *(*hit_test)(cs_desktop_t *self, uint32_t x, uint32_t y);
    cs_window_t *(*taskbar_nth)(cs_desktop_t *self, int n);
    int (*taskbar_count)(cs_desktop_t *self);

    /* 桌面配置与壁纸方法 */
    void (*init)(cs_desktop_t *self, uint32_t width, uint32_t height);
    int (*load_config)(cs_desktop_t *self, const char *path);
    int (*background_init)(cs_desktop_t *self, uint32_t width, uint32_t height);
    int (*background_ready)(cs_desktop_t *self);
    const uint32_t *(*background_pixels)(cs_desktop_t *self);
    void (*background_free)(cs_desktop_t *self);

    /* 桌面图标方法 */
    void (*reload)(cs_desktop_t *self);
    void (*refresh)(cs_desktop_t *self);
    int (*icon_count)(cs_desktop_t *self);
    const cs_desk_icon_style_t *(*icon_style)(cs_desktop_t *self);
    void (*icon_rect)(cs_desktop_t *self, int n, comp_rect_t *r);
    int (*icon_at)(cs_desktop_t *self, uint32_t x, uint32_t y);
    int (*icons_bbox)(cs_desktop_t *self, comp_rect_t *r);
    int (*item_kind)(cs_desktop_t *self, int n);
    int (*item_is_app)(cs_desktop_t *self, int n);
    const char *(*item_app)(cs_desktop_t *self, int n);
    const char *(*item_label)(cs_desktop_t *self, int n);
    int (*selected_count)(cs_desktop_t *self);
    bool (*is_selected)(cs_desktop_t *self, int n);
    void (*select_one)(cs_desktop_t *self, int n);
    void (*clear_selection)(cs_desktop_t *self);
    int (*select_band)(cs_desktop_t *self, uint32_t x0, uint32_t y0,
                       uint32_t x1, uint32_t y1);
    bool (*drag_active)(cs_desktop_t *self);
    int (*drag_start)(cs_desktop_t *self, int anchor, uint32_t mx,
                      uint32_t my);
    int (*drag_move)(cs_desktop_t *self, uint32_t mx, uint32_t my);
    void (*drag_end)(cs_desktop_t *self);
    void (*open_item)(cs_desktop_t *self, int n);
    int (*new_item)(cs_desktop_t *self, int kind);
    int (*delete_item)(cs_desktop_t *self, int n);
    int (*rename_begin)(cs_desktop_t *self, int n);
    int (*rename_active)(cs_desktop_t *self);
    int (*rename_active_for)(cs_desktop_t *self, int n);
    const char *(*rename_text)(cs_desktop_t *self);
    int (*rename_len)(cs_desktop_t *self);
    int (*rename_key)(cs_desktop_t *self, uint16_t code, int value);
    int (*rename_text_cp)(cs_desktop_t *self, uint32_t cp);
    int (*rename_commit)(cs_desktop_t *self);
    void (*rename_cancel)(cs_desktop_t *self);
    int (*get_icon_size)(cs_desktop_t *self);
    int (*get_sort)(cs_desktop_t *self);
    int (*get_auto_arrange)(cs_desktop_t *self);
    int (*get_align_grid)(cs_desktop_t *self);
    int (*get_show_icons)(cs_desktop_t *self);
    void (*set_icon_size)(cs_desktop_t *self, int size);
    void (*set_sort)(cs_desktop_t *self, int sort);
    void (*toggle_auto_arrange)(cs_desktop_t *self);
    void (*toggle_align_grid)(cs_desktop_t *self);
    void (*toggle_show_icons)(cs_desktop_t *self);
};

/* 构造/绑定桌面对象方法。 */
void cs_desktop_init(cs_desktop_t *self);

typedef struct cs_compositor cs_compositor_t;
typedef struct cs_renderer cs_renderer_t;
typedef struct cs_taskbar cs_taskbar_t;

#define RENDER_DIRTY_MAX 64
#define CLIP_RECTS_MAX 64

/* 渲染器 */
struct cs_renderer
{
    cs_compositor_t *owner;

    uint32_t *px;
    uint32_t *front;
    uint32_t *back;
    uint32_t stride;
    uint32_t width;
    uint32_t height;
    uint32_t scale;
    uint32_t phys_w_mm;
    uint32_t cx;
    uint32_t cy;
    uint32_t max_x;
    uint32_t max_y;
    int dirty;

    comp_rect_t render_dirty[RENDER_DIRTY_MAX];
    int render_dirty_count;
    int cursor_drawn;
    comp_rect_t cursor_drawn_rect;
    comp_rect_t menu_shown_rect;
    comp_rect_t band_shown_rect;
    comp_rect_t switcher_shown_rect;
    comp_rect_t startmenu_shown_rect;
    comp_rect_t calendar_shown_rect;
    comp_rect_t ime_shown_rect;
    comp_rect_t clip_a[CLIP_RECTS_MAX];
    comp_rect_t clip_b[CLIP_RECTS_MAX];
    int fb_unstable;

    int (*init)(cs_renderer_t *self, uint32_t *front, uint32_t stride,
                uint32_t width, uint32_t height, uint32_t phys_w_mm);
    void (*present)(cs_renderer_t *self);
    void (*clear)(cs_renderer_t *self);
    int (*poll_reinit)(cs_renderer_t *self);
    void (*paint_desktop_rect)(cs_renderer_t *self, uint32_t x, uint32_t y,
                               uint32_t w, uint32_t h);
    void (*paint_move_gap)(cs_renderer_t *self, cs_window_t *w,
                           const comp_rect_t *oldf);
    void (*paint_grow_gap)(cs_renderer_t *self, cs_window_t *w,
                           const comp_rect_t *oldf);
    void (*composite_pending)(cs_renderer_t *self);
    void (*repaint_all_composite)(cs_renderer_t *self);

    void (*fill)(cs_renderer_t *self, uint32_t x, uint32_t y, uint32_t w,
                 uint32_t h, uint32_t color);
    void (*fill_clip)(cs_renderer_t *self, uint32_t x, uint32_t y, uint32_t w,
                      uint32_t h, uint32_t color, const comp_rect_t *clip);
    void (*fill_round_clip)(cs_renderer_t *self, uint32_t x, uint32_t y,
                            uint32_t w, uint32_t h, uint32_t radius,
                            uint8_t corners, uint32_t color,
                            const comp_rect_t *clip);
    int (*round_contains)(cs_renderer_t *self, uint32_t x, uint32_t y,
                          uint32_t w, uint32_t h, uint32_t radius,
                          uint8_t corners, uint32_t px, uint32_t py);
    int (*round_span)(cs_renderer_t *self, uint32_t x, uint32_t y,
                      uint32_t w, uint32_t h, uint32_t radius,
                      uint8_t corners, uint32_t py, uint32_t *sx0,
                      uint32_t *sx1);
    void (*glyph_clip)(cs_renderer_t *self, uint32_t x, uint32_t y, char ch,
                       uint32_t fg, const comp_rect_t *clip);
    void (*glyph)(cs_renderer_t *self, uint32_t x, uint32_t y, char ch,
                  uint32_t fg);
    uint32_t (*text_clip)(cs_renderer_t *self, uint32_t x, uint32_t y,
                          const char *s, unsigned long n, uint32_t fg,
                          const comp_rect_t *clip);
    uint32_t (*text_width)(cs_renderer_t *self, const char *s,
                           unsigned long n);
    void (*blit_rect)(cs_renderer_t *self, uint32_t sx, uint32_t sy,
                      uint32_t w, uint32_t h, uint32_t dx, uint32_t dy);
    uint32_t (*title_h)(cs_renderer_t *self);
};

void cs_renderer_init(cs_renderer_t *self, cs_compositor_t *owner);

/* 任务栏 */
struct cs_taskbar
{
    cs_compositor_t *owner;
    cw_button_t settings_btn;
    int muted;
    int battery_cached;
    int tz_minutes;
    uint32_t last_minute;

    uint32_t (*height)(cs_taskbar_t *self);
    void (*paint)(cs_taskbar_t *self);
    void (*repaint)(cs_taskbar_t *self);
    void (*tick)(cs_taskbar_t *self);
    void (*set_timezone)(cs_taskbar_t *self, int minutes);
    long (*local_wall_time)(cs_taskbar_t *self);
    void (*toggle_volume)(cs_taskbar_t *self);
    int (*volume_muted)(cs_taskbar_t *self);

    void (*start_rect)(cs_taskbar_t *self, comp_rect_t *r);
    int (*start_hit)(cs_taskbar_t *self, uint32_t x, uint32_t y);
    void (*win_rect)(cs_taskbar_t *self, int n, comp_rect_t *r);
    int (*win_at)(cs_taskbar_t *self, uint32_t x, uint32_t y);
    void (*tray_rect)(cs_taskbar_t *self, int id, comp_rect_t *r);
    int (*tray_hit)(cs_taskbar_t *self, int id, uint32_t x, uint32_t y);
    void (*ime_rect)(cs_taskbar_t *self, comp_rect_t *r);
    int (*ime_hit)(cs_taskbar_t *self, uint32_t x, uint32_t y);
    void (*clock_rect)(cs_taskbar_t *self, comp_rect_t *r);
    int (*clock_hit)(cs_taskbar_t *self, uint32_t x, uint32_t y);
    void (*settings_rect)(cs_taskbar_t *self, comp_rect_t *r);
    int (*settings_hit)(cs_taskbar_t *self, uint32_t x, uint32_t y);
    int (*window_count)(cs_taskbar_t *self);
    cs_window_t *(*window_nth)(cs_taskbar_t *self, int n);
};

void cs_taskbar_init(cs_taskbar_t *self, cs_compositor_t *owner);

typedef struct cs_cursor cs_cursor_t;

/* 光标 */
struct cs_cursor
{
    cs_compositor_t *owner;
    int shape;

    void (*init)(cs_cursor_t *self);
    void (*update)(cs_cursor_t *self);
    void (*invalidate)(cs_cursor_t *self);
    void (*overlay)(cs_cursor_t *self, uint32_t *dst, uint32_t stride,
                    uint32_t width, uint32_t height, uint32_t cx,
                    uint32_t cy);
    void (*current_rect)(cs_cursor_t *self, comp_rect_t *out);
};

void cs_cursor_init(cs_cursor_t *self, cs_compositor_t *owner);

#define COMP_IPC_MAX_PENDING 8
typedef struct cs_ipc cs_ipc_t;

/* IPC 服务对象：监听/待接收连接、收发缓冲、客户端建窗和应用启动 */
struct cs_ipc
{
    cs_compositor_t *owner;
    int listen_fd;
    int pending[COMP_IPC_MAX_PENDING];
    uint8_t payload[COMP_MAX_PAYLOAD];
    comp_hdr_t cmdh;
    uint8_t sendb[COMP_MAX_PAYLOAD + sizeof(comp_hdr_t)];
    uint32_t spawn_req_id;
    int spawn_fd;

    int (*listen)(cs_ipc_t *self);
    int (*collect_poll_fds)(cs_ipc_t *self, int *fds, int max);
    int (*poll_accept)(cs_ipc_t *self);
    int (*poll_privates)(cs_ipc_t *self);
    void (*flush_geoms)(cs_ipc_t *self);
    void (*composite_ack)(cs_ipc_t *self);
    void (*broadcast_locale)(cs_ipc_t *self, uint8_t lang);

    void (*spawn_prog)(cs_ipc_t *self, const char *path, const char *name,
                       int slot);
    void (*spawn_terminal)(cs_ipc_t *self);
    void (*spawn_explorer)(cs_ipc_t *self);
    void (*spawn_settings)(cs_ipc_t *self);
    void (*spawn_notepad)(cs_ipc_t *self);
    int (*spawn_busy)(cs_ipc_t *self, int slot, uint64_t now_ms);
    void (*spawn_clear_by_title)(cs_ipc_t *self, const char *title);
    void (*spawn_poll_resp)(cs_ipc_t *self);
};

void cs_ipc_init(cs_ipc_t *self, cs_compositor_t *owner);

#define SWITCHER_MAX 16
typedef struct cs_switcher cs_switcher_t;

/* Alt+Tab 窗口切换器对象：窗口列表、选中项和离屏浮层 */
struct cs_switcher
{
    cs_compositor_t *owner;
    int opened;
    int count;
    int sel;
    unsigned long seqs[SWITCHER_MAX];
    char titles[SWITCHER_MAX][64];

    uint32_t *layer_px;
    size_t layer_cap;
    uint32_t layer_x;
    uint32_t layer_y;
    uint32_t layer_w;
    uint32_t layer_h;
    int layer_valid;

    void (*open)(cs_switcher_t *self, int reverse);
    void (*cycle)(cs_switcher_t *self, int reverse);
    void (*commit)(cs_switcher_t *self);
    void (*cancel)(cs_switcher_t *self);
    int (*active)(cs_switcher_t *self);
    int (*bounds)(cs_switcher_t *self, comp_rect_t *r);
    void (*draw_overlay)(cs_switcher_t *self, uint32_t *dst, uint32_t stride,
                         uint32_t width, uint32_t height);
};

void cs_switcher_init(cs_switcher_t *self, cs_compositor_t *owner);

#define STARTMENU_SEARCH_MAX 48
#define STARTMENU_APP_MAX 4
typedef struct cs_startmenu cs_startmenu_t;

/* 开始菜单对象：搜索框、应用列表、电源操作和离屏浮层 */
struct cs_startmenu
{
    cs_compositor_t *owner;
    int opened;
    int hover;
    int search_focus;
    int search_len;
    int shift;
    int filtered[STARTMENU_APP_MAX];
    int nfiltered;
    char search[STARTMENU_SEARCH_MAX];

    uint32_t *layer_px;
    size_t layer_cap;
    uint32_t layer_x;
    uint32_t layer_y;
    uint32_t layer_w;
    uint32_t layer_h;
    int layer_valid;

    void (*open)(cs_startmenu_t *self);
    void (*close)(cs_startmenu_t *self);
    void (*toggle)(cs_startmenu_t *self);
    int (*active)(cs_startmenu_t *self);
    int (*text_cp)(cs_startmenu_t *self, uint32_t cp);
    int (*on_click)(cs_startmenu_t *self, uint32_t x, uint32_t y);
    int (*on_motion)(cs_startmenu_t *self, uint32_t x, uint32_t y);
    int (*on_key)(cs_startmenu_t *self, uint16_t code, int value);
    int (*bounds)(cs_startmenu_t *self, comp_rect_t *r);
    void (*draw_overlay)(cs_startmenu_t *self, uint32_t *dst, uint32_t stride,
                         uint32_t width, uint32_t height);
};

void cs_startmenu_init(cs_startmenu_t *self, cs_compositor_t *owner);

#define LOGIN_MAX_USERS 8
#define LOGIN_NAME_MAX 32
#define LOGIN_PW_MAX 64
#define LOGIN_MSG_MAX 96

typedef struct cs_login_user
{
    char name[LOGIN_NAME_MAX];
    char gecos[48];
    uint32_t uid;
    uint32_t gid;
} cs_login_user_t;

typedef struct cs_login cs_login_t;

struct cs_login
{
    cs_compositor_t *owner;
    int active;
    int locked;
    int user_count;
    cs_login_user_t users[LOGIN_MAX_USERS];
    int selected;
    int hover;
    char password[LOGIN_PW_MAX];
    int pw_len;
    int shift;
    char message[LOGIN_MSG_MAX];
    int message_kind;
    int has_current;
    char current_name[LOGIN_NAME_MAX];
    uint32_t current_uid;
    uint32_t current_gid;

    uint32_t *layer_px;
    size_t layer_cap;
    uint32_t layer_w;
    uint32_t layer_h;
    int layer_valid;

    uint32_t *bg_px;
    size_t bg_cap;
    uint32_t bg_w;
    uint32_t bg_h;
    int bg_valid;

    void (*begin)(cs_login_t *self);
    void (*lock_screen)(cs_login_t *self);
    void (*logout)(cs_login_t *self);
    int (*is_active)(cs_login_t *self);
    void (*on_key)(cs_login_t *self, uint16_t code, int value);
    void (*on_click)(cs_login_t *self, uint32_t x, uint32_t y);
    void (*on_motion)(cs_login_t *self, uint32_t x, uint32_t y);
    void (*draw_overlay)(cs_login_t *self, uint32_t *dst, uint32_t stride,
                         uint32_t width, uint32_t height);
};

void cs_login_init(cs_login_t *self, cs_compositor_t *owner);

/* 合成器服务 */
struct cs_compositor
{
    cs_desktop_t desktop;
    cs_renderer_t renderer;
    cs_taskbar_t taskbar;
    cs_cursor_t cursor;
    cs_ipc_t ipc;
    cs_switcher_t switcher;
    cs_startmenu_t startmenu;
    cs_login_t login;

    /* 输入设备 fd */
    int mouse_fd;
    int key_fd;

    /* 服务生命周期 */
    int (*init)(cs_compositor_t *self);
    int (*run)(cs_compositor_t *self);
    void (*wait_events)(cs_compositor_t *self, int timeout_ms);
    void (*fatal)(cs_compositor_t *self, const char *reason)
        __attribute__((noreturn));
};

extern cs_compositor_t g_compositor;

#define DESK_DBL_MS 500

/* 重画整列图标（选中态变化时用） */
void repaint_desktop_icons(void);
/* 当前桌面框选矩形；返回 1 表示正在框选 */
int desktop_band_rect(comp_rect_t *r);

#define TASKBAR_BG 0x001C1C1Cu
#define TASKBAR_BORDER 0x00303030u

#define TRAY_BTN_CHEVRON 0
#define TRAY_BTN_LANG 1
#define TRAY_BTN_IME 2
#define TRAY_BTN_WIFI 3
#define TRAY_BTN_VOLUME 4
#define TRAY_BTN_BATTERY 5
#define TRAY_BTN_COUNT 6

cs_window_t *cs_desktop_new_window(cs_desktop_t *desktop);
cs_window_t *cs_desktop_first(cs_desktop_t *desktop);
cs_window_t *cs_desktop_next(cs_desktop_t *desktop, cs_window_t *window);
void cs_desktop_unlink_z(cs_desktop_t *desktop, cs_window_t *window);
cs_window_t *cs_desktop_by_seq(cs_desktop_t *desktop, unsigned long seq);
int cs_desktop_focus_raise(cs_desktop_t *desktop, cs_window_t *window);
void cs_desktop_refocus_top(cs_desktop_t *desktop);
cs_window_t *cs_desktop_hit_test(cs_desktop_t *desktop, uint32_t x, uint32_t y);
cs_window_t *cs_desktop_taskbar_nth(cs_desktop_t *desktop, int n);
int cs_desktop_taskbar_count(cs_desktop_t *desktop);

void win_teardown(cs_window_t *w, const char *why);
void repaint_all(void);
void layout_changed(void);
void win_dirty_rect(cs_window_t *w, uint32_t x, uint32_t y,
                    uint32_t wdt, uint32_t hgt);
int move_window(cs_window_t *w, int nx, int ny);
int resize_window(cs_window_t *w, int mode, uint32_t cx, uint32_t cy);
void win_sync_client(cs_window_t *w);
int win_sync_buffer(cs_window_t *w);
void win_minimize(cs_window_t *w);
void win_toggle_max(cs_window_t *w);
/* 拖动窗口到边缘吸附：左半屏/右半屏/最大化；restore 为拖动前矩形 */
#define WIN_SNAP_LEFT 0
#define WIN_SNAP_RIGHT 1
#define WIN_SNAP_MAX 2
int win_snap_window(cs_window_t *w, int mode, const comp_rect_t *restore);

uint32_t clamp_u32(int v, uint32_t max);

void exec_fill(const uint8_t *p);
void exec_text(const uint8_t *p, unsigned long len);
void exec_scroll(const uint8_t *p, unsigned long len);

/* ipc.c：与客户端的 socket 协议 */
int evt_send_on(cs_window_t *w, uint16_t type, const void *payload,
                unsigned long len);
int forward_events(cs_window_t *w, const input_event_t *evs, long nev);
int send_cursor(cs_window_t *w);
int send_win_geom(cs_window_t *w);
int send_win_geom_move(cs_window_t *w);
/* 焦点通知只影响客户端自绘状态，丢失不致命：非阻塞发送 */
void ipc_send_focus(cs_window_t *w, uint32_t on);
void do_close(cs_window_t *w);

/* input.c：输入解释（返回 1 表示本轮有活干，主循环据此决定是否 sleep） */
int poll_mouse(int mfd);
int poll_keyboard(int kfd);

#endif
