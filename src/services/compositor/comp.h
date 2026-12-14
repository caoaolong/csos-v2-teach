#ifndef CSOS_COMP_INNER_H
#define CSOS_COMP_INNER_H


#include <stdint.h>
#include <stddef.h>
#include <stdbool.h>
#include <unistd.h>
#include <errno.h>
#include <input.h>
#include <comp_ipc.h>

#define COMP_BG_RGB 0x000F0F12u
#define COMP_FG_RGB 0x00E8E8E8u
#define COMP_DIM_FG 0x00888888u
#define COMP_TITLE_ACTIVE 0x000078D7u
#define COMP_TITLE_IDLE 0x00606060u

#define COMP_BORDER 1

struct win
{
    bool focused;
    comp_rect_t frame; /* 含标题栏/边框 */
    comp_rect_t win;   /* 客户区（裁剪与坐标原点） */
    char title[32];
    unsigned long seq; /* 建窗序号：任务栏按它稳定排列，聚焦/置顶不改变 */
    bool minimized;     /* 最小化：不绘制、不参与命中，任务栏标签常驻 */
    bool maximized;     /* 最大化：frame 铺满桌面，restore 存还原几何 */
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
    struct win *tnext; /* 创建顺序链表（任务栏用） */
    struct win *tprev;
    uint32_t *buf;        /* 后备像素，客户区坐标，bw*bh 个 u32 */
    uint32_t bw;          /* 后备宽（像素，应 == win.w） */
    uint32_t bh;          /* 后备高（像素，应 == win.h） */
    comp_rect_t dirty;    /* 脏包围盒（客户区坐标），dirty_valid 时有效 */
    bool dirty_valid;     /* 有未合成的脏区 */
    bool has_content;     /* 收到过第一笔客户绘制，可合成 */
    bool damage_shown;    /* 本轮 present 已上屏脏区，待发 FRAME_DONE */
    bool geom_pending;    /* 挪动/缩放后待补发的 WIN_GEOM（非阻塞，可合并） */
    bool expose_pending;  /* 缩放后待补发的 EXPOSE */
    unsigned long dirty_seq; /* 累脏单调序号 */
    unsigned long shown_seq; /* 已上屏到的 dirty_seq */
    unsigned long acked_seq; /* 已确认到的 dirty_seq */
};

extern struct win **g_z;
extern int g_nwin;
extern struct win *g_focus;
extern uint32_t g_mbuttons;
extern struct win *g_dragwin;
extern struct win *g_btnwin;
extern int g_btnid;

/* ---- 应用启动闸门 ----
 * 每个可启动程序一个槽位：同一程序在启动中时忽略重复点击，不同程序互不影响。
 * 这样某个程序起不来（EXEC 失败、客户端卡住）只会锁住它自己，
 * 不会像以前那样一个全局 g_spawn_pending 把整个桌面（含设置钮）锁死十几秒。
 * 超时用"输入事件时间戳"判定（鼠标事件自带 time_ms），不新增系统调用。 */
#define SPAWN_SLOT_FM 0
#define SPAWN_SLOT_TERM 1
#define SPAWN_SLOT_SETTINGS 2
#define SPAWN_SLOT_N 3
#define SPAWN_TIMEOUT_MS 4000u

extern int g_spawn_pending;                    /* SPAWN_SLOT_* 的位图 */
extern uint64_t g_spawn_deadline[SPAWN_SLOT_N]; /* 各槽位超时时刻（事件时间） */
extern uint64_t g_now_ms;                       /* 最近一次输入事件时间 */

/* 该程序是否仍在启动中：已超时的槽位顺手清掉（并记一条失败日志） */
int spawn_busy(int slot, uint64_t now_ms);
/* 窗口建好后按标题清掉对应槽位（fm 的窗口标题是 "files"） */
void spawn_clear_by_title(const char *title);

extern int g_drag_ox;
extern int g_drag_oy;
extern unsigned long g_evt_drops;
extern unsigned long g_layout_gen;
extern struct win *g_resizewin;
extern int g_resize_mode;
extern struct win *g_curw;

extern int g_desk_sel;      /* 选中的桌面图标序号，-1 表示无选中 */
#define DESK_DBL_MS 500
/* 桌面图标：序号即从上到下的排列顺序，input.c 双击时按序号分派启动 */
#define DESK_ICON_MYPC 0
#define DESK_ICON_TERM 1
int desktop_icon_count(void);
void desktop_icon_rect(int n, comp_rect_t *r);
/* 命中测试：返回图标序号，未命中 -1 */
int desktop_icon_at(uint32_t x, uint32_t y);
/* 重画整列图标（选中态变化时用） */
void repaint_desktop_icons(void);

extern bool g_settings_armed;
void settings_btn_rect(comp_rect_t *r);
int in_settings_btn(uint32_t x, uint32_t y);

struct win *win_new(void);
struct win *win_first(void);
struct win *win_next(struct win *w);
void win_unlink_z(struct win *w);
struct win *win_by_seq(unsigned long seq);
void win_teardown(struct win *w, const char *why);
void repaint_all(void);
void repaint_layout(void);
void layout_changed(void);
/* 返回 1=焦点/z 序/可见性有变化（已重排）；0=本来就在顶层聚焦（未重画） */
int win_focus_raise(struct win *w);
void refocus_top(void);
int move_window(struct win *w, int nx, int ny);
int resize_window(struct win *w, int mode, uint32_t cx, uint32_t cy);
void win_sync_client(struct win *w);
int win_sync_buffer(struct win *w);
void win_minimize(struct win *w);
void win_toggle_max(struct win *w);
struct win *hit_top(uint32_t x, uint32_t y);
struct win *taskbar_nth(int n);
/* 当前任务栏标签总数（伸缩排布用） */
int taskbar_count(void);

extern uint32_t *g_px;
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
void win_dirty_rect(struct win *w, uint32_t x, uint32_t y,
                    uint32_t wdt, uint32_t hgt);
void paint_move_gap(struct win *w, const comp_rect_t *oldf);
/* 缩放重绘的新增桌面部分：oldf 为缩放前窗框，只补新长出的条带 */
void paint_grow_gap(struct win *w, const comp_rect_t *oldf);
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

/* ipc.c：与客户端的 socket 协议 */
int evt_send_on(struct win *w, uint16_t type, const void *payload,
                unsigned long len);
int forward_events(struct win *w, const input_event_t *evs, long nev);
int send_cursor(struct win *w);
int send_win_geom(struct win *w);
int send_win_geom_move(struct win *w);
/* 焦点通知只影响客户端自绘状态，丢失不致命：非阻塞发送 */
void ipc_send_focus(struct win *w, uint32_t on);
/* 把待发的 WIN_GEOM 用非阻塞方式补发（客户端慢时合并到下一轮） */
void ipc_flush_geoms(void);
void composite_ack(void);
void spawn_term(void);
void spawn_fm(void);
void spawn_settings(void);
/* slot 传 -1 表示不受启动闸门约束（调试/一次性启动用） */
void spawn_prog(const char *path, const char *name, int slot);
void spawn_poll_resp(void);
void do_close(struct win *w);
int ipc_listen(void);
int ipc_poll_accept(void);
int ipc_poll_privates(void);

/* input.c：输入解释（返回 1 表示本轮有活干，主循环据此决定是否 sleep） */
int poll_mouse(int mfd);
int poll_keyboard(int kfd);

#endif
