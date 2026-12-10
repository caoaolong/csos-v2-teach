#ifndef CSOS_FM_INNER_H
#define CSOS_FM_INNER_H


#include <stdint.h>
#include <stddef.h>
#include <stdbool.h>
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

extern uint32_t g_wx;
extern uint32_t g_wy;
extern uint32_t g_ww;
extern uint32_t g_wh;
extern uint32_t g_cols;
extern uint32_t g_rows;
extern uint32_t g_cw;
extern uint32_t g_ch;

extern bool g_is_root;
extern csos_part_t g_parts[FM_MAX_PARTS];
extern long g_nparts;
extern csos_dirent_t g_ents[FM_MAX_ENTS];
extern long g_nents;
extern char g_path[FM_PATH_MAX];
extern long g_sel;
extern long g_top;
extern char g_status[FM_PATH_MAX];

long fm_visible_rows(void);
long fm_row_count(void);
void fm_to_root(void);
int fm_open_sel(void);
void fm_back(void);
void fm_move_sel(long delta);
void fm_clamp_view(void);
int fm_goto_prefix(unsigned long len);
int fm_enter_mount(int k);
int fm_mount_at(int k);

/* ---- 增删改（nav.c + main.c） ---- */
#define FM_PROMPT_NONE 0
#define FM_PROMPT_MKDIR 1
#define FM_PROMPT_RENAME 2
#define FM_PROMPT_DELETE 3
#define FM_PROMPT_MAX 64

extern int g_prompt_kind;
extern char g_prompt_buf[FM_PROMPT_MAX];
extern unsigned long g_prompt_len;
extern bool g_shift;

int fm_reload(void);
int fm_sel_path(char *out, unsigned long cap, int *is_dir);
void fm_status_set(const char *msg);
int fm_prompt_begin(int kind);
int fm_prompt_key(uint16_t code);

/* ---- 绘制（ui.c） ---- */
int send_fill(uint32_t x, uint32_t y, uint32_t w, uint32_t h, uint32_t color);
int send_text(uint32_t x, uint32_t y, uint32_t color,
              const char *s, unsigned long n);
int full_redraw(void);
int draw_status_row(void);
long fm_sidebar_hit(uint32_t x, uint32_t y);
int fm_div_hit(uint32_t x, uint32_t y);
int fm_drag_to(uint32_t x);

extern uint32_t g_side_w;
extern uint32_t g_btn_back_x0;
extern uint32_t g_btn_root_x0;
extern uint32_t g_btn_w;
extern int g_nsegs;
extern uint32_t g_seg_x0[FM_MAX_SEGS];
extern uint32_t g_seg_x1[FM_MAX_SEGS];
extern unsigned long g_seg_len[FM_MAX_SEGS];
extern int g_side_rows;

extern int g_ax;
extern int g_ay;
extern uint32_t g_mbuttons;
extern uint32_t g_focused;
extern uint64_t g_last_click_ms;
extern long g_last_click_row;

extern int g_cmdfd;
extern int g_evtfd;
extern comp_reader_t g_evtr;
extern uint8_t g_evt_payload[COMP_MAX_PAYLOAD];
extern comp_hdr_t g_evth;

int fm_handshake(void);

#endif
