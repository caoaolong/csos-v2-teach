#ifndef CSOS_TERMINAL_INNER_H
#define CSOS_TERMINAL_INNER_H


#include <stdint.h>
#include <stddef.h>
#include <stdbool.h>
#include <unistd.h>
#include <errno.h>
#include <string.h>
#include <comp_ipc.h>
#include <input.h>
#include <dirent.h>

#define TERMINAL_BG 0x000C0C0Cu
#define TERMINAL_FG 0x00CCCCCCu
#define TERMINAL_DIM_FG 0x00999999u

#define TERMINAL_MAX_COLS 256
#define TERMINAL_MAX_ROWS 96

#define SHELL_MAX_LINE 256
#define SHELL_MAX_ARGS 16
#define HIST_N 32

#define CURSOR_BLINK_TICKS 100
#define TERMINAL_WHEEL_LINES 3

extern uint32_t g_wx;
extern uint32_t g_wy;
extern uint32_t g_ww;
extern uint32_t g_wh;
extern uint32_t g_cols;
extern uint32_t g_rows;
extern uint32_t g_cx;
extern uint32_t g_cy;
extern uint32_t g_cw;
extern uint32_t g_ch;
extern uint32_t g_ox;
extern uint32_t g_oy;

extern char g_screen[TERMINAL_MAX_ROWS][TERMINAL_MAX_COLS];

extern int g_mx;
extern int g_my;
extern uint32_t g_mbuttons;
extern uint32_t g_focused;

extern uint32_t g_attr[TERMINAL_MAX_ROWS][TERMINAL_MAX_COLS];
extern uint32_t g_ansi_fg;
extern int g_ansi_st;
extern int g_ansi_params[8];
extern int g_ansi_n;

extern bool g_cursor_on;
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
uint32_t terminal_sbw(void);
int draw_scrollbar(void);
int screen_scroll_by(int lines);
int screen_pointer_move(int mx, int my);
int screen_pointer_button(int pressed, int mx, int my);
/* 清屏快路径：整窗一次 FILL + 状态栏，避免逐行重画塞满 cmd 管道 */
int screen_clear(void);
int scroll_up(void);
int terminal_putc(char ch);
int terminal_puts(const char *s);
int terminal_batch_begin(void);
int terminal_batch_end(void);
void terminal_reset(void);
/* 空闲节拍：有输入保持可见并重启周期，否则按节拍闪烁。返回 0 正常，-1 需重连 */
int screen_tick(int has_input);

extern char g_line[SHELL_MAX_LINE + 1];
extern unsigned long g_line_len;
extern char g_argbuf[1024];
extern char *g_argv[SHELL_MAX_ARGS + 1];
extern uint8_t g_cap[1024];

extern char g_cwd_buf[256];
extern char g_exec_path[512];

extern bool g_shift;
extern bool g_ctrl;

extern unsigned long g_cur;
extern uint32_t g_lsx;
extern uint32_t g_lsy;
extern unsigned long g_vis_len;
extern char g_hist[HIST_N][SHELL_MAX_LINE + 1];
extern unsigned long g_hist_len[HIST_N];
extern int g_hist_count;
extern int g_hist_idx;
extern char g_draft[SHELL_MAX_LINE + 1];
extern unsigned long g_draft_len;

extern char g_comp_dir[256];
extern csos_dirent_t g_comp_ents[64];

extern int g_last_exit;

int shell_prompt(void);
int shell_reanchor(void);
int shell_redraw(void);
int shell_child_fd(void);
int shell_child_tick(void);
int hist_nav(int dir);
int shell_complete(void);
int shell_on_key(char ch);
/* 输入事件分发（按键/修饰/历史/补全/字符）：返回 0 正常，-1 需重连 */
int shell_on_evts(const input_event_t *evs, long nev);

extern int g_cmdfd;
extern int g_evtfd;
extern comp_reader_t g_evtr;

extern uint8_t g_evt_payload[COMP_MAX_PAYLOAD];
extern comp_hdr_t g_evth;

int terminal_handshake(void);

#endif
