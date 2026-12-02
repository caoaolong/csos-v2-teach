#ifndef CSOS_FM_INNER_H
#define CSOS_FM_INNER_H

/* fm 内部共享契约：文件管理器（“此电脑”）。
 * 顶层列分区（SYS_PARTS），进入已挂载分区后用 getdents 浏览目录。
 * 大缓冲放 bss（用户栈仅一页），栈帧只留标量。 */

#include <stdint.h>
#include <stddef.h>
#include <unistd.h>
#include <errno.h>
#include <string.h>
#include <comp_ipc.h>
#include <input.h>
#include <dirent.h>
#include <parts.h>
#include <cwidget.h>

#define FM_BG 0x000F0F12u
#define FM_FG 0x00E8E8E8u
#define FM_DIM 0x00888888u
#define FM_TOOL_BG 0x002A2A32u
#define FM_SIDE_BG 0x001A1A22u
#define FM_SIDE_BORDER 0x0033333Cu
#define FM_SEL_BG 0x000078D7u
#define FM_HOVER_BG 0x0033333Cu
#define FM_DIR_FG 0x0066CCFFu
#define FM_DIR_ICON 0x00DDBB33u
#define FM_DIR_ICON2 0x00907718u
#define FM_FILE_ICON 0x00CCCCCCu
#define FM_FILE_ICON2 0x00888888u
#define FM_DISK_ICON 0x0088AACCu
#define FM_DISK_ICON2 0x00445566u

#define FM_MAX_ENTS 128
#define FM_MAX_PARTS 16
#define FM_PATH_MAX 256
#define FM_MAX_SEGS 32

/* ---- 几何（WIN_GEOM 下发） ---- */
extern uint32_t g_wx;
extern uint32_t g_wy;
extern uint32_t g_ww;
extern uint32_t g_wh;
extern uint32_t g_cols;
extern uint32_t g_rows; /* 含顶栏 + 底状态行 */
extern uint32_t g_cw;   /* 单元格像素宽 = 8*scale */
extern uint32_t g_ch;   /* 单元格像素高 = 16*scale */

/* ---- 导航模型（nav.c） ---- */
extern int g_is_root; /* 1=此电脑（分区表），0=目录 */
extern csos_part_t g_parts[FM_MAX_PARTS];
extern long g_nparts;
extern csos_dirent_t g_ents[FM_MAX_ENTS];
extern long g_nents;
extern char g_path[FM_PATH_MAX];
extern long g_sel; /* 选中行（模型下标），-1=无 */
extern long g_top; /* 首个可见行 */
extern char g_status[FM_PATH_MAX];

long fm_visible_rows(void);
long fm_row_count(void);
void fm_to_root(void);
int fm_open_sel(void); /* 打开选中行：分区进挂载点/目录进子目录；失败留状态 */
void fm_back(void);
void fm_move_sel(long delta);
void fm_clamp_view(void);
int fm_goto_prefix(unsigned long len); /* 面包屑：路径截到 len 字符处重列 */
int fm_enter_mount(int k);             /* 侧栏：进第 k 个已挂载分区 */
int fm_mount_at(int k);                /* 第 k 个已挂载分区在 g_parts 的下标 */

/* ---- 绘制（ui.c） ---- */
int send_fill(uint32_t x, uint32_t y, uint32_t w, uint32_t h, uint32_t color);
int send_text(uint32_t x, uint32_t y, uint32_t color,
              const char *s, unsigned long n);
int full_redraw(void);
int draw_status_row(void);

/* 布局命中数据：paint 时填写，点击处理据此路由 */
extern uint32_t g_side_w;       /* 侧栏像素宽 */
extern uint32_t g_btn_back_x0; /* 工具栏两钮 */
extern uint32_t g_btn_root_x0;
extern uint32_t g_btn_w;
extern int g_nsegs;            /* 面包屑段数（0=This PC，i>=1=路径前缀） */
extern uint32_t g_seg_x0[FM_MAX_SEGS];
extern uint32_t g_seg_x1[FM_MAX_SEGS];
extern unsigned long g_seg_len[FM_MAX_SEGS]; /* 段 i 对应的路径字符长 */
extern int g_side_rows;        /* 侧栏行数：0=This PC，k>=1=第 k 个已挂载分区 */

/* ---- 输入 ---- */
extern int g_ax; /* 跟踪的光标屏坐标（CURSOR 校准 + REL 累加） */
extern int g_ay;
extern uint32_t g_mbuttons;
extern uint32_t g_focused;
extern uint64_t g_last_click_ms;
extern long g_last_click_row;

/* ---- ipc.c ---- */
extern int g_cmdfd;
extern int g_evtfd;
extern comp_reader_t g_evtr;
extern uint8_t g_evt_payload[COMP_MAX_PAYLOAD];
extern comp_hdr_t g_evth;

int fm_handshake(void);

#endif /* CSOS_FM_INNER_H */
