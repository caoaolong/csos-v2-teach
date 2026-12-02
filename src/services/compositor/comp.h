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

/* 窗口对象：堆分配，window.c 拥有；各模块只存指针，不存槽位号。
 * seq 全局递增永不复用：任务栏排序、悬停签名、私有管道命名都用它。
 * buf 为本窗后备像素（客户区坐标原点，w*h 个 u32，无内容时为 NULL）：
 * 客户端 FILL/TEXT 只写 buf 并累计脏区；合成器按需拼到后缓冲。
 * 脏区为包围盒（dirty_valid 置位时有效）；dirty_seq 每次累脏 +1，
 * shown_seq 记已上屏到的 seq，acked_seq 记已确认到的 seq。 */
struct win
{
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
    struct win *tnext; /* 创建顺序链表（任务栏用） */
    struct win *tprev;
    uint32_t *buf;        /* 后备像素，客户区坐标，bw*bh 个 u32 */
    uint32_t bw;          /* 后备宽（像素，应 == win.w） */
    uint32_t bh;          /* 后备高（像素，应 == win.h） */
    comp_rect_t dirty;    /* 脏包围盒（客户区坐标），dirty_valid 时有效 */
    int dirty_valid;      /* 有未合成的脏区 */
    int has_content;      /* 收到过第一笔客户绘制，可合成 */
    int damage_shown;     /* 本轮 present 已上屏脏区，待发 FRAME_DONE */
    unsigned long dirty_seq; /* 累脏单调序号 */
    unsigned long shown_seq; /* 已上屏到的 dirty_seq */
    unsigned long acked_seq; /* 已确认到的 dirty_seq */
};

extern struct win **g_z; /* z 序指针数组，底→顶（动态扩容） */
extern int g_nwin;       /* 存活窗口数 */
extern struct win *g_focus; /* 聚焦窗口，NULL=无 */
extern uint32_t g_mbuttons; /* 按键电平：bit0 左 bit1 右 bit2 中 */
extern struct win *g_dragwin; /* 正在拖拽的窗口（单指针） */
extern struct win *g_btnwin;  /* 标题栏按钮已 arm 的窗口，NULL=无 */
extern int g_btnid;     /* 已 arm 的按钮 id（CAP_*），-1=无 */
extern int g_spawn_armed; /* 在任务栏启动钮上按下，松开即拉起 */
extern int g_spawn_pending; /* 已 fork 等对端 CREATE；防连点起两个 */
extern int g_spawn_ttl;     /* pending 超时计数 */
extern int g_drag_ox;       /* 抓取点相对窗左上角偏移 */
extern int g_drag_oy;
extern unsigned long g_evt_drops;
extern unsigned long g_layout_gen; /* 布局/重排代数：输入层据此判断悬停重绘是否安全 */
extern struct win *g_resizewin; /* 正在缩放的窗口（单指针），NULL=无 */
extern int g_resize_mode;       /* 缩放模式（FRAME_HIT_* 边框/角码） */
extern struct win *g_curw; /* 当前服务窗口（exec_* 用它定位客户区） */

/* 桌面图标（render.c）：单击选中 / 双击打开的落点与重画 */
extern int g_desk_sel;
#define DESK_DBL_MS 500 /* 双击间隔上限（ms） */
void desktop_icon_rect(comp_rect_t *r);
int desktop_icon_at(uint32_t x, uint32_t y);
void repaint_desktop_icon(void);

/* 任务栏最右侧设置钮 */
extern int g_settings_armed; /* 在设置钮上按下，松开即拉起 */
void settings_btn_rect(comp_rect_t *r);
int in_settings_btn(uint32_t x, uint32_t y);

struct win *win_new(void); /* 堆分配并挂入 z 序/创建链表；失败返回 NULL */
struct win *win_first(void); /* 创建顺序遍历起点（ipc 轮询用） */
struct win *win_next(struct win *w);
void win_unlink_z(struct win *w);
struct win *win_by_seq(unsigned long seq); /* 按建窗序号回找（悬停签名用） */
void win_teardown(struct win *w, const char *why, int drain_evt);
void repaint_all(void);
void repaint_layout(void);
void layout_changed(void);
/* 返回 1=焦点/z 序/可见性有变化（已重排）；0=本来就在顶层聚焦（未重画） */
int win_focus_raise(struct win *w);
void refocus_top(void);
int move_window(struct win *w, int nx, int ny);
int resize_window(struct win *w, int mode, uint32_t cx, uint32_t cy);
void win_sync_client(struct win *w);
int win_sync_buffer(struct win *w); /* 后备缓冲跟随客户区尺寸 */
void win_minimize(struct win *w);
void win_toggle_max(struct win *w);
struct win *hit_top(uint32_t x, uint32_t y);
/* 第 n 个任务栏标签对应的窗口（按建窗序号稳定排列）；无则 NULL */
struct win *taskbar_nth(int n);
/* 当前任务栏标签总数（伸缩排布用） */
int taskbar_count(void);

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
extern int g_dirty; /* 本轮有绘制：主循环收尾需 present_frame */

void render_init(uint32_t *px, uint32_t stride, uint32_t w, uint32_t h,
                 uint32_t phys_w_mm);
void clear_screen(void);
uint32_t clamp_u32(int v, uint32_t max);
/* 裁剪绘制原语：按钮/窗框组件共用（坐标为屏坐标） */
void comp_fill_clip(uint32_t x, uint32_t y, uint32_t w, uint32_t h,
                    uint32_t color, const comp_rect_t *clip);
/* 文字统一透明语义：无墨不碰目标（调用方先铺底），有墨按 alpha 混 fg。
 * 矢量优先（tfont 生效时），点阵仅为降级兜底——新 UI 禁止绕开此二函数。 */
void comp_glyph_clip(uint32_t x, uint32_t y, char ch, uint32_t fg,
                     const comp_rect_t *clip);
void comp_fill(uint32_t x, uint32_t y, uint32_t w, uint32_t h, uint32_t color);
void comp_glyph(uint32_t x, uint32_t y, char ch, uint32_t fg);
/* 块搬移（屏坐标）：拖动窗口时整体搬运客户区像素，重叠安全 */
void blit_rect(uint32_t sx, uint32_t sy, uint32_t w, uint32_t h,
               uint32_t dx, uint32_t dy);
/* 脏了就整帧搬运上屏；主循环收尾调用，一轮最多一次 */
void present_frame(void);
/* 运行时分辨率变更跟进：重读 /dev/fb0，变化则重建合成管线并重发 GEOM。
 * 返回 1=已重建，0=无变化，-1=失败（保持旧档） */
int display_poll_reinit(void);
uint32_t taskbar_h(void);
uint32_t title_h(void);
int in_taskbtn(uint32_t x, uint32_t y);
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
void cursor_paint(uint32_t cx, uint32_t cy, int erase);
void exec_fill(const uint8_t *p);
void exec_text(const uint8_t *p, unsigned long len);

/* ipc.c：与客户端的管道协议 */
void drain_fd(int fd);
void drain_evt_pipe_slot(unsigned id);
int evt_send_on(struct win *w, uint16_t type, const void *payload,
                unsigned long len);
int forward_events(struct win *w, const input_event_t *evs, long nev);
int send_cursor(struct win *w);
int send_win_geom(struct win *w);
int send_win_geom_move(struct win *w); /* 移动落位：几何+焦点，不带 EXPOSE */
void composite_ack(void); /* 已上屏脏区发 FRAME_DONE（丢弃容忍） */
void spawn_term(void);
void spawn_fm(void);
void spawn_settings(void);
void spawn_prog(const char *path, const char *name);
void do_close(struct win *w);
int ipc_handshake(void);
int ipc_poll_rendezvous(void);
int ipc_poll_privates(void);

/* input.c：输入解释（返回 1 表示本轮有活干，主循环据此决定是否 sleep） */
int poll_mouse(int mfd);
int poll_keyboard(int kfd);

#endif /* CSOS_COMP_INNER_H */
