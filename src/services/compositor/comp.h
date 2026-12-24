#ifndef CSOS_COMP_INNER_H
#define CSOS_COMP_INNER_H

#include <stdint.h>
#include <stddef.h>
#include <stdbool.h>
#include <unistd.h>
#include <errno.h>
#include <input.h>
#include <comp_ipc.h>
#include "widget.h"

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
};

extern cs_desktop_t g_desktop;

/* 构造/绑定桌面单例方法，并初始化非零默认值。 */
void cs_desktop_init(void);

/* 旧全局变量名兼容层：现有 input/ipc/render 等模块无需一次性改名。 */
#define g_whead g_desktop.window_head
#define g_wtail g_desktop.window_tail
#define g_z g_desktop.z_order
#define g_zcap g_desktop.z_capacity
#define g_nwin g_desktop.window_count
#define g_focus g_desktop.focused_window
#define g_mbuttons g_desktop.mouse_buttons
#define g_dragwin g_desktop.drag_window
#define g_btnwin g_desktop.button_window
#define g_btnid g_desktop.button_id
#define g_resizewin g_desktop.resize_window
#define g_resize_mode g_desktop.resize_mode
#define g_settings_armed g_desktop.settings_armed
#define g_spawn_pending g_desktop.spawn_pending
#define g_spawn_deadline g_desktop.spawn_deadline
#define g_now_ms g_desktop.now_ms
#define g_drag_ox g_desktop.drag_offset_x
#define g_drag_oy g_desktop.drag_offset_y
#define g_evt_drops g_desktop.event_drops
#define g_layout_gen g_desktop.layout_generation
#define g_curw g_desktop.current_window
#define g_win_seq g_desktop.window_sequence

/* 该程序是否仍在启动中：已超时的槽位顺手清掉（并记一条失败日志） */
int spawn_busy(int slot, uint64_t now_ms);
/* 窗口建好后按标题清掉对应槽位（客户端标题需与槽位定义一致） */
void spawn_clear_by_title(const char *title);

extern int g_desk_sel; /* 选中的桌面图标序号，-1 表示无选中 */
#define DESK_DBL_MS 500
/* 桌面图标：序号即从上到下的排列顺序，input.c 双击时按序号分派启动 */
#define DESK_ICON_EXPLORER 0
#define DESK_ICON_TERMINAL 1
#define DESK_ICON_NOTEPAD 2

/* 桌面应用图标统一规格（逻辑像素，实际渲染乘以桌面 scale）：
 * 固定卡片宽高、图标绘制区、图标与标签间距、标签字号，以及网格间距。
 * 所有图标共享同一套布局/选中背景/标签绘制，避免各图标各自定义尺寸。 */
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

/* 单个桌面应用图标描述：只提供标签与统一绘制区内的图形回调，
 * 位置、卡片尺寸、选中态、图标与文字间距、字体大小均由统一规格控制。 */
typedef struct cs_desk_icon
{
    const char *app;
    uint16_t label_id; /* i18n.h 的 STR_* 文本编号 */
} cs_desk_icon_t;

int desktop_icon_count(void);
void desktop_icon_rect(int n, comp_rect_t *r);
/* 命中测试：返回图标序号，未命中 -1 */
int desktop_icon_at(uint32_t x, uint32_t y);
/* 重画整列图标（选中态变化时用） */
void repaint_desktop_icons(void);
/* 当前桌面框选矩形；返回 1 表示正在框选 */
int desktop_band_rect(comp_rect_t *r);
/* 启动桌面图标对应的应用（双击或右键菜单 Open） */
void desktop_open_icon(int ic);

void settings_btn_rect(comp_rect_t *r);
void start_btn_rect(comp_rect_t *r);
int start_btn_hit(uint32_t x, uint32_t y);
void ime_btn_rect(comp_rect_t *r);
int ime_btn_hit(uint32_t x, uint32_t y);
void clock_btn_rect(comp_rect_t *r);
int clock_btn_hit(uint32_t x, uint32_t y);
long comp_local_wall_time(void);

#define TRAY_BTN_CHEVRON 0
#define TRAY_BTN_LANG 1
#define TRAY_BTN_IME 2
#define TRAY_BTN_WIFI 3
#define TRAY_BTN_VOLUME 4
#define TRAY_BTN_BATTERY 5
#define TRAY_BTN_COUNT 6
void tray_btn_rect(int id, comp_rect_t *r);
int tray_btn_hit(int id, uint32_t x, uint32_t y);
void tray_toggle_volume(void);
int tray_volume_muted(void);

void taskbar_tick(void);
void comp_set_timezone(int minutes);
extern cs_button_t g_settings_btn;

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

cs_window_t *cs_window_new(void);
/* 兼容旧入口，等价于 cs_window_new() */
cs_window_t *win_new(void);
cs_window_t *win_first(void);
cs_window_t *win_next(cs_window_t *w);
void win_unlink_z(cs_window_t *w);
cs_window_t *win_by_seq(unsigned long seq);
void win_teardown(cs_window_t *w, const char *why);
void repaint_all(void);
void repaint_layout(void);
void layout_changed(void);
/* 返回 1=焦点/z 序/可见性有变化（已重排）；0=本来就在顶层聚焦（未重画） */
int win_focus_raise(cs_window_t *w);
void refocus_top(void);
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
cs_window_t *hit_top(uint32_t x, uint32_t y);
cs_window_t *taskbar_nth(int n);
/* 当前任务栏标签总数（伸缩排布用） */
int taskbar_count(void);

extern uint32_t *g_px;
extern uint32_t *g_front;
extern uint32_t g_stride;
extern uint32_t g_width;
extern uint32_t g_height;
extern uint32_t g_scale;
extern uint32_t g_phys_w_mm;
extern uint32_t g_cx;
extern uint32_t g_cy;
extern uint32_t g_max_x;
extern uint32_t g_max_y;
extern int g_dirty;

int render_geometry_ok(uint32_t stride, uint32_t w, uint32_t h);
int render_init(uint32_t *px, uint32_t stride, uint32_t w, uint32_t h,
                uint32_t phys_w_mm);
void clear_screen(void);
uint32_t clamp_u32(int v, uint32_t max);
/* 裁剪绘制原语：按钮/窗框组件共用（坐标为屏坐标） */
void comp_fill_clip(uint32_t x, uint32_t y, uint32_t w, uint32_t h,
                    uint32_t color, const comp_rect_t *clip);
/* 圆角矩形：支持指定角、亚像素抗锯齿边角；clip 为裁剪矩形 */
void comp_fill_round_clip(uint32_t x, uint32_t y, uint32_t w, uint32_t h,
                          uint32_t radius, uint8_t corners, uint32_t color,
                          const comp_rect_t *clip);
/* 判断像素中心是否在圆角矩形内（用于窗口命中测试） */
int comp_round_contains(uint32_t x, uint32_t y, uint32_t w, uint32_t h,
                        uint32_t radius, uint8_t corners,
                        uint32_t px, uint32_t py);
/* 计算某一行的水平可见区间 [*sx0, *sx1)（用于圆角裁剪与边框绘制） */
int comp_round_span(uint32_t x, uint32_t y, uint32_t w, uint32_t h,
                    uint32_t radius, uint8_t corners, uint32_t py,
                    uint32_t *sx0, uint32_t *sx1);
void comp_glyph_clip(uint32_t x, uint32_t y, char ch, uint32_t fg,
                     const comp_rect_t *clip);
/* UTF-8 文本按码点绘制（ASCII 1 格、CJK 2 格），返回像素宽 */
uint32_t comp_text_clip(uint32_t x, uint32_t y, const char *s,
                        unsigned long n, uint32_t fg,
                        const comp_rect_t *clip);
uint32_t comp_text_width(const char *s, unsigned long n);
void comp_fill(uint32_t x, uint32_t y, uint32_t w, uint32_t h, uint32_t color);
void comp_glyph(uint32_t x, uint32_t y, char ch, uint32_t fg);
/* 块搬移（屏坐标）：拖动窗口时整体搬运客户区像素，重叠安全 */
void blit_rect(uint32_t sx, uint32_t sy, uint32_t w, uint32_t h,
               uint32_t dx, uint32_t dy);
/* 脏了就整帧搬运上屏；主循环收尾调用，一轮最多一次 */
void present_frame(void);
int display_poll_reinit(void);
uint32_t taskbar_h(void);
uint32_t title_h(void);
void winbtn_rect(int n, comp_rect_t *r);
int winbtn_at(uint32_t x, uint32_t y);
void paint_taskbar(void);
/* 只重画任务栏条：悬停反馈用，不碰桌面其余部分 */
void repaint_taskbar(void);
void paint_desktop_rect(uint32_t x, uint32_t y, uint32_t w, uint32_t h);
/* 移动重绘的桌面部分：oldf 为移动前窗框，只补被腾出的条带 */
void win_dirty_rect(cs_window_t *w, uint32_t x, uint32_t y,
                    uint32_t wdt, uint32_t hgt);
void paint_move_gap(cs_window_t *w, const comp_rect_t *oldf);
/* 缩放重绘的新增桌面部分：oldf 为缩放前窗框，只补新长出的条带 */
void paint_grow_gap(cs_window_t *w, const comp_rect_t *oldf);
/* 每主循环收尾：把有脏窗口拼上屏，供 present 一次搬运 */
void composite_pending(void);
/* 整屏合成（罕见布局变化用，不通知客户端） */
void repaint_all_composite(void);

/* cursor.c：光标形状与绘制（热点偏移、悬停选形） */
void cursor_init(void);
void cursor_update(void);
void cursor_invalidate(void);
/* 把当前光标叠加到目标缓冲区（不修改场景缓冲区） */
void cursor_overlay(uint32_t *dst, uint32_t stride, uint32_t width,
                    uint32_t height, uint32_t cx, uint32_t cy);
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
/* 把待发的 WIN_GEOM 用非阻塞方式补发（客户端慢时合并到下一轮） */
void ipc_flush_geoms(void);
void composite_ack(void);
void spawn_terminal(void);
void spawn_explorer(void);
void spawn_settings(void);
void spawn_notepad(void);
/* slot 传 -1 表示不受启动闸门约束（调试/一次性启动用） */
void spawn_prog(const char *path, const char *name, int slot);
void spawn_poll_resp(void);
void do_close(cs_window_t *w);
int ipc_listen(void);
int ipc_poll_accept(void);
int ipc_poll_privates(void);
/* 收集 compositor 需要等待的 IPC fd（监听、pending、spawn、窗口命令通道） */
int ipc_collect_poll_fds(int *fds, int max);

/* input.c：输入解释（返回 1 表示本轮有活干，主循环据此决定是否 sleep） */
int poll_mouse(int mfd);
int poll_keyboard(int kfd);

/* i18n.c：语言切换（读取 /etc/system.cfg，广播 COMP_MSG_LOCALE） */
void ipc_broadcast_locale(uint8_t lang);

#endif
