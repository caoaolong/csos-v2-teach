#ifndef CSOS_COMP_INNER_H
#define CSOS_COMP_INNER_H

/* compositor 内部共享契约：各模块只经此处访问其它模块的状态。
 * 内存策略不变：大缓冲放 bss（用户栈仅一页），栈帧只留标量。 */

#include <stdint.h>
#include <stddef.h>
#include <unistd.h>
#include <errno.h>
#include <input.h>
#include <comp_ipc.h>

/* 全局配色（窗框/任务栏/按钮组件共用） */
#define COMP_BG_RGB 0x000F0F12u
#define COMP_FG_RGB 0x00E8E8E8u
#define COMP_DIM_FG 0x00888888u
#define COMP_TITLE_ACTIVE 0x000078D7u
#define COMP_TITLE_IDLE 0x00606060u

/* 窗框几何（窗口布局与绘制共用） */
#define COMP_BORDER 1

/* 窗口槽位：window.c 拥有 */
struct win
{
    int used;
    int focused;
    comp_rect_t frame; /* 含标题栏/边框 */
    comp_rect_t win;   /* 客户区（裁剪与坐标原点） */
    char title[32];
    unsigned long seq; /* 建窗序号：任务栏按它稳定排列，聚焦/置顶不改变 */
    int minimized;     /* 最小化：不绘制、不参与命中，任务栏标签常驻 */
    int maximized;     /* 最大化：frame 铺满桌面，restore 存还原几何 */
    comp_rect_t restore;
    int cmdfd; /* C→S 读端（私有对） */
    int evtfd; /* S→C 写端（私有对） */
    comp_reader_t cmdr;
    int established; /* 私有 cmd 上收到过完整帧 */
    int eof_grace;   /* 未建立期的 EOF 计数 */
    int cursor_sent; /* 光标已同步 */
    uint32_t sent_cx;
    uint32_t sent_cy;
};

extern struct win g_wins[COMP_MAX_WIN];
extern int g_z[COMP_MAX_WIN]; /* z 序，底→顶存槽位号 */
extern int g_nwin;
extern int g_focus; /* 聚焦槽位，-1=无 */
extern uint32_t g_mbuttons; /* 按键电平：bit0 左 bit1 右 bit2 中 */
extern int g_dragwin;       /* 正在拖拽的窗口槽位（单指针） */
extern int g_btnwin;        /* 标题栏按钮已 arm 的窗口槽位，-1=无 */
extern int g_btnid;         /* 已 arm 的按钮 id（CAP_*），-1=无 */
extern int g_spawn_armed;   /* 在任务栏启动钮上按下，松开即拉起 */
extern int g_spawn_pending; /* 已 fork 等对端 CREATE；防连点起两个 */
extern int g_spawn_ttl;     /* pending 超时计数 */
extern int g_drag_ox;       /* 抓取点相对窗左上角偏移 */
extern int g_drag_oy;
extern unsigned long g_evt_drops;
extern unsigned long g_layout_gen; /* 布局/重排代数：输入层据此判断悬停重绘是否安全 */
extern int g_resizewin;  /* 正在缩放的窗口槽位（单指针），-1=无 */
extern int g_resize_mode; /* 缩放模式（FRAME_HIT_* 边框/角码） */
extern struct win *g_curw; /* 当前服务窗口（exec_* 用它定位客户区） */

struct win *win_at(int idx);
int win_alloc(void);
void win_unlink_z(int idx);
void win_teardown(int idx, const char *why, int drain_evt);
void repaint_all(void);
void repaint_layout(void);
void layout_changed(void);
/* 返回 1=焦点/z 序/可见性有变化（已重排）；0=本来就在顶层聚焦（未重画） */
int win_focus_raise(int idx);
void refocus_top(void);
int move_window(struct win *w, int nx, int ny);
int resize_window(struct win *w, int mode, uint32_t cx, uint32_t cy);
void win_sync_client(struct win *w);
void win_minimize(struct win *w);
void win_toggle_max(struct win *w);
int hit_top(uint32_t x, uint32_t y);
/* 第 n 个任务栏标签对应的窗口槽位（按建窗序号稳定排列）；无则 -1 */
int taskbar_nth(int n);

/* render.c：帧缓冲与绘制状态 */
extern uint32_t *g_px;
extern uint32_t g_stride;
extern uint32_t g_width;
extern uint32_t g_height;
extern uint32_t g_scale;    /* 字号整数倍率 */
extern uint32_t g_phys_w_mm; /* 显示器物理宽（EDID，0=未知） */
extern uint32_t g_cx;
extern uint32_t g_cy;
extern uint32_t g_max_x;
extern uint32_t g_max_y;

void render_init(uint32_t *px, uint32_t stride, uint32_t w, uint32_t h,
                 uint32_t phys_w_mm);
void clear_screen(void);
uint32_t clamp_u32(int v, uint32_t max);
/* 裁剪绘制原语：按钮/窗框组件共用（坐标为屏坐标） */
void comp_fill_clip(uint32_t x, uint32_t y, uint32_t w, uint32_t h,
                    uint32_t color, const comp_rect_t *clip);
void comp_glyph_clip(uint32_t x, uint32_t y, char ch, uint32_t fg,
                     uint32_t bg, const comp_rect_t *clip);
void comp_fill(uint32_t x, uint32_t y, uint32_t w, uint32_t h, uint32_t color);
void comp_glyph(uint32_t x, uint32_t y, char ch, uint32_t fg, uint32_t bg);
uint32_t taskbar_h(void);
uint32_t title_h(void);
int in_taskbtn(uint32_t x, uint32_t y);
void winbtn_rect(int n, comp_rect_t *r);
int winbtn_at(uint32_t x, uint32_t y);
void paint_taskbar(void);
/* 只重画任务栏条：悬停反馈用，不碰桌面其余部分 */
void repaint_taskbar(void);
void paint_desktop_rect(uint32_t x, uint32_t y, uint32_t w, uint32_t h);

/* cursor.c：光标形状与绘制（热点偏移、悬停选形） */
void cursor_init(void);
void cursor_update(void);
void cursor_invalidate(void);
void cursor_paint(uint32_t cx, uint32_t cy, int erase);
void exec_fill(const uint8_t *p);
void exec_text(const uint8_t *p, unsigned long len);

/* ipc.c：与客户端的管道协议 */
void drain_fd(int fd);
void drain_evt_pipe_slot(int idx);
int evt_send_on(struct win *w, uint16_t type, const void *payload,
                unsigned long len);
int forward_events(struct win *w, const input_event_t *evs, long nev);
int send_cursor(struct win *w);
int send_win_geom(struct win *w);
void spawn_term(void);
void do_close(struct win *w);
int ipc_handshake(void);
int ipc_poll_rendezvous(void);
int ipc_poll_privates(void);

/* input.c：输入解释（返回 1 表示本轮有活干，主循环据此决定是否 sleep） */
int poll_mouse(int mfd);
int poll_keyboard(int kfd);

#endif /* CSOS_COMP_INNER_H */
