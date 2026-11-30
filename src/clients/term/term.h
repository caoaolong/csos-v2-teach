#ifndef CSOS_TERM_INNER_H
#define CSOS_TERM_INNER_H

/* term 内部共享契约：各模块只经此处访问对方状态。
 * 网格 backing 与行缓冲一律放 bss（用户栈仅一页），栈帧只留标量。 */

#include <stdint.h>
#include <stddef.h>
#include <unistd.h>
#include <errno.h>
#include <string.h>
#include <comp_ipc.h>
#include <input.h>
#include <dirent.h>

#define TERM_BG 0x000F0F12u
#define TERM_FG 0x00E8E8E8u
#define TERM_DIM_FG 0x00888888u

/* 网格 backing 上限（纯防爆 sanity 值，不参与布局） */
#define TERM_MAX_COLS 256
#define TERM_MAX_ROWS 96

#define SHELL_MAX_LINE 256
#define SHELL_MAX_ARGS 16
#define HIST_N 32

/* 文本光标（下划线式）：主循环空闲时按节拍闪烁 */
#define CURSOR_BLINK_TICKS 100 /* idle 循环约 5ms/次 -> 约 500ms */

/* ---- screen.c：网格、绘制、ANSI、文本光标 ---- */
extern uint32_t g_wx;
extern uint32_t g_wy;
extern uint32_t g_ww; /* 窗口像素宽 */
extern uint32_t g_wh; /* 窗口像素高 */
extern uint32_t g_cols;
extern uint32_t g_rows; /* 含底行状态行 */
extern uint32_t g_cx;
extern uint32_t g_cy;
extern uint32_t g_cw; /* 单元格像素宽 = 8*scale */
extern uint32_t g_ch; /* 单元格像素高 = 16*scale */
extern uint32_t g_ox; /* 恒 0：左上对齐，不居中 */
extern uint32_t g_oy;

extern char g_screen[TERM_MAX_ROWS][TERM_MAX_COLS];

extern int g_mx; /* 状态行用的鼠标位置 */
extern int g_my;
extern uint32_t g_mbuttons;
extern uint32_t g_focused; /* compositor 告知的焦点状态 */

extern uint32_t g_attr[TERM_MAX_ROWS][TERM_MAX_COLS];
extern uint32_t g_ansi_fg;
extern int g_ansi_st; /* 0 普通 1 见ESC 2 CSI 参数中 */
extern int g_ansi_params[8];
extern int g_ansi_n;

extern int g_cursor_on;
extern unsigned long g_tick;
extern unsigned long g_last_toggle;

int send_fill(uint32_t x, uint32_t y, uint32_t w, uint32_t h, uint32_t color);
int send_text(uint32_t x, uint32_t y, uint32_t color,
              const char *s, unsigned long n);
uint32_t cell_x(uint32_t cx);
uint32_t cell_y(uint32_t cy);
int draw_cell(uint32_t cx, uint32_t cy);
int draw_row(uint32_t cy);
int draw_status(void);
int cursor_hide(void);
int cursor_show(void);
int full_redraw(void);
void scroll_up(void);
int term_putc(char ch);
int term_puts(const char *s);
void term_reset(void);
/* 空闲节拍：有输入保持可见并重启周期，否则按节拍闪烁。返回 0 正常，-1 需重连 */
int screen_tick(int has_input);

/* ---- shell.c：行编辑、历史、补全、命令执行 ---- */
extern char g_line[SHELL_MAX_LINE + 1];
extern unsigned long g_line_len;
extern char g_argbuf[SHELL_MAX_LINE + 1];
extern char *g_argv[SHELL_MAX_ARGS + 1];
extern uint8_t g_cap[256];

extern char g_cwd_buf[256];
extern char g_exec_path[256 + 6];

extern int g_shift; /* Shift 电平：term 自跟踪 */
extern int g_ctrl;  /* Ctrl 电平：同上 */

extern unsigned long g_cur;   /* 行内光标 0..g_line_len */
extern uint32_t g_lsx;        /* 本行输入起始格（prompt 末尾） */
extern uint32_t g_lsy;
extern unsigned long g_vis_len; /* 当前已渲染的行字符数 */
extern char g_hist[HIST_N][SHELL_MAX_LINE + 1];
extern unsigned long g_hist_len[HIST_N];
extern int g_hist_count;
extern int g_hist_idx; /* -1=正在输的行，否则历史下标（0=最旧） */
extern char g_draft[SHELL_MAX_LINE + 1];
extern unsigned long g_draft_len;

extern char g_comp_dir[256];
extern csos_dirent_t g_comp_ents[64];

extern int g_last_exit; /* 上条外部命令 exit 码，圆点颜色据此而定 */

int shell_prompt(void);
int shell_reanchor(void); /* resize 后重建输入行（复用已有提示符） */
int shell_redraw(void);
int hist_nav(int dir);
int shell_complete(void);
int shell_on_key(char ch);
/* 输入事件分发（按键/修饰/历史/补全/字符）：返回 0 正常，-1 需重连 */
int shell_on_evts(const input_event_t *evs, long nev);

/* ---- ipc.c：与 compositor 的握手 ---- */
extern int g_cmdfd; /* 写：渲染命令 */
extern int g_evtfd; /* 读：输入事件 */
extern comp_reader_t g_evtr;

extern uint8_t g_evt_payload[COMP_MAX_PAYLOAD];
extern comp_hdr_t g_evth;

int term_handshake(void);

#endif /* CSOS_TERM_INNER_H */
