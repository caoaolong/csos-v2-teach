#ifndef CSOS_EXPLORER_INNER_H
#define CSOS_EXPLORER_INNER_H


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
#include <lang.h>

/* ---- 界面文本映射（English / 简体中文） ---- */
enum
{
    EXSTR_THIS_PC = 0,
    EXSTR_NAME,
    EXSTR_SIZE,
    EXSTR_ITEMS,
    EXSTR_OP_MKDIR,
    EXSTR_OP_RENAME,
    EXSTR_OP_RMDIR,
    EXSTR_OP_RM,
    EXSTR_PROMPT_MKDIR,
    EXSTR_PROMPT_RENAME,
    EXSTR_PROMPT_DELETE_PREFIX,
    EXSTR_PROMPT_DELETE_SUFFIX,
    EXSTR_MKDIR_TOO_LONG,
    EXSTR_RENAME_TOO_LONG,
    EXSTR_CREATED,
    EXSTR_RENAMED,
    EXSTR_DELETED,
    EXSTR_SELECT_ITEM,
    EXSTR_NOT_MOUNTED,
    EXSTR_CANNOT_LIST,
    EXSTR_NOT_A_DIR,
    EXSTR_NO_PARTS,
    EXSTR_ERR_EXISTS,
    EXSTR_ERR_NOT_FOUND,
    EXSTR_ERR_NOT_EMPTY,
    EXSTR_ERR_IS_DIR,
    EXSTR_ERR_ROFS,
    EXSTR_ERR_NOSPC,
    EXSTR_ERR_BUSY,
    EXSTR_ERR_FAILED,
    EXSTR_COUNT
};

extern int g_lang;
const char *explorer_tr(int id);

#define EXPLORER_BG 0x001F1F1Fu
#define EXPLORER_FG 0x00F3F3F3u
#define EXPLORER_DIM 0x00A0A0A0u
#define EXPLORER_TOOL_BG 0x002B2B2Bu
#define EXPLORER_SIDE_BG 0x00202020u
#define EXPLORER_SIDE_BORDER 0x00383838u
#define EXPLORER_SEL_BG 0x002D5A7Bu
#define EXPLORER_HOVER_BG 0x00333333u
#define EXPLORER_DIR_FG 0x0060CDFFu
#define EXPLORER_DIR_ICON 0x00FFC83Du
#define EXPLORER_DIR_ICON2 0x00D9A626u
#define EXPLORER_FILE_ICON 0x00E0E0E0u
#define EXPLORER_FILE_ICON2 0x00909090u
#define EXPLORER_DISK_ICON 0x0090B0CCu
#define EXPLORER_DISK_ICON2 0x00507088u

#define EXPLORER_MAX_ENTS 128
#define EXPLORER_MAX_PARTS 16
#define EXPLORER_PATH_MAX 256
#define EXPLORER_MAX_SEGS 32

extern uint32_t g_wx;
extern uint32_t g_wy;
extern uint32_t g_ww;
extern uint32_t g_wh;
extern uint32_t g_cols;
extern uint32_t g_rows;
extern uint32_t g_cw;
extern uint32_t g_ch;

extern bool g_is_root;
extern csos_part_t g_parts[EXPLORER_MAX_PARTS];
extern long g_nparts;
extern csos_dirent_t g_ents[EXPLORER_MAX_ENTS];
extern long g_nents;
extern char g_path[EXPLORER_PATH_MAX];
extern long g_sel;
extern long g_top;
extern char g_status[EXPLORER_PATH_MAX];

long explorer_visible_rows(void);
long explorer_row_count(void);
void explorer_to_root(void);
int explorer_open_sel(void);
void explorer_back(void);
void explorer_move_sel(long delta);
void explorer_clamp_view(void);
int explorer_goto_prefix(unsigned long len);
int explorer_enter_mount(int k);
int explorer_mount_at(int k);

/* ---- 增删改（nav.c + main.c） ---- */
#define EXPLORER_PROMPT_NONE 0
#define EXPLORER_PROMPT_MKDIR 1
#define EXPLORER_PROMPT_RENAME 2
#define EXPLORER_PROMPT_DELETE 3
#define EXPLORER_PROMPT_MAX 64

extern int g_prompt_kind;
extern char g_prompt_buf[EXPLORER_PROMPT_MAX];
extern unsigned long g_prompt_len;
extern bool g_shift;

int explorer_reload(void);
int explorer_sel_path(char *out, unsigned long cap, int *is_dir);
void explorer_status_set(const char *msg);
int explorer_prompt_begin(int kind);
int explorer_prompt_key(uint16_t code);

/* ---- 绘制（ui.c） ---- */
int send_fill(uint32_t x, uint32_t y, uint32_t w, uint32_t h, uint32_t color);
int send_text(uint32_t x, uint32_t y, uint32_t color,
              const char *s, unsigned long n);
int full_redraw(void);
int draw_status_row(void);
long explorer_sidebar_hit(uint32_t x, uint32_t y);
int explorer_div_hit(uint32_t x, uint32_t y);
int explorer_drag_to(uint32_t x);

extern uint32_t g_side_w;
extern uint32_t g_btn_back_x0;
extern uint32_t g_btn_root_x0;
extern uint32_t g_btn_w;
extern int g_nsegs;
extern uint32_t g_seg_x0[EXPLORER_MAX_SEGS];
extern uint32_t g_seg_x1[EXPLORER_MAX_SEGS];
extern unsigned long g_seg_len[EXPLORER_MAX_SEGS];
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

int explorer_handshake(void);

#endif
