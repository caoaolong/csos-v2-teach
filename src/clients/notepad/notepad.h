#ifndef CSOS_NOTEPAD_INNER_H
#define CSOS_NOTEPAD_INNER_H


#include <stdint.h>
#include <stddef.h>
#include <stdbool.h>
#include <unistd.h>
#include <errno.h>
#include <string.h>
#include <fcntl.h>
#include <comp_ipc.h>
#include <input.h>
#include <cwidget.h>
#include <lang.h>

/* ---- 界面文本映射（English / 简体中文） ---- */
enum
{
    NPSTR_BTN_NEW = 0,
    NPSTR_BTN_OPEN,
    NPSTR_BTN_SAVE,
    NPSTR_BTN_SAVEAS,
    NPSTR_PROMPT_OPEN,
    NPSTR_PROMPT_SAVEAS,
    NPSTR_HINT,
    NPSTR_LN,
    NPSTR_COL,
    NPSTR_NEW_FILE,
    NPSTR_OPENED,
    NPSTR_SAVED,
    NPSTR_FILE_TOO_LARGE,
    NPSTR_EMPTY_FILENAME,
    NPSTR_CANCELED,
    NPSTR_BUFFER_FULL,
    NPSTR_OP_OPEN,
    NPSTR_OP_READ,
    NPSTR_OP_SAVE,
    NPSTR_ERR_NOT_FOUND,
    NPSTR_ERR_PERM,
    NPSTR_ERR_ISDIR,
    NPSTR_ERR_NOSPC,
    NPSTR_ERR_NAME_LONG,
    NPSTR_ERR_FAILED,
    NPSTR_COUNT
};

extern int g_lang;
const char *notepad_tr(int id);

#define NP_BG 0x001F1F1Fu
#define NP_FG 0x00F3F3F3u
#define NP_DIM 0x00A0A0A0u
#define NP_TOOL_BG 0x002B2B2Bu
#define NP_FIELD_BG 0x00181818u
#define NP_SEL_BG 0x002D5A7Bu
#define NP_TEXT_CAP 32768
#define NP_PATH_MAX 256

#define NP_PROMPT_NONE 0
#define NP_PROMPT_OPEN 1
#define NP_PROMPT_SAVE_AS 2

#define NP_BTN_COUNT 4
#define NP_BTN_NEW 0
#define NP_BTN_OPEN 1
#define NP_BTN_SAVE 2
#define NP_BTN_SAVEAS 3

extern uint32_t g_wx;
extern uint32_t g_wy;
extern uint32_t g_ww;
extern uint32_t g_wh;
extern uint32_t g_cols;
extern uint32_t g_rows;
extern uint32_t g_cw;
extern uint32_t g_ch;

extern char g_text_buf[NP_TEXT_CAP];
extern cw_textarea_t g_ta;
extern char g_path_buf[NP_PATH_MAX];
extern cw_input_t g_prompt_in;
extern int g_prompt_kind;
extern bool g_dirty;
extern char g_status[128];

extern int g_ax;
extern int g_ay;
extern uint32_t g_mbuttons;
extern uint32_t g_focused;
extern bool g_shift;
extern bool g_ctrl;

extern int g_cmdfd;
extern int g_evtfd;
extern comp_reader_t g_evtr;
extern uint8_t g_evt_payload[COMP_MAX_PAYLOAD];
extern comp_hdr_t g_evth;

int notepad_handshake(void);

/* ui.c */
int send_fill(uint32_t x, uint32_t y, uint32_t w, uint32_t h, uint32_t color);
int send_text(uint32_t x, uint32_t y, uint32_t color,
              const char *s, unsigned long n);
void notepad_update_layout(void);
void notepad_button_rect(int idx, uint32_t *x, uint32_t *y, uint32_t *w,
                         uint32_t *h);
int notepad_button_at(int cx, int cy);
int notepad_textarea_hit(int cx, int cy);
int notepad_prompt_hit(int cx, int cy);
void notepad_sync_cursor(void);
int full_redraw(void);

/* main.c */
void notepad_status_set(const char *s);
void notepad_new_document(void);
int notepad_prompt_begin(int kind);

#endif
