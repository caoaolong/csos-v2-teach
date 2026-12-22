#ifndef CSOS_SETTINGS_INNER_H
#define CSOS_SETTINGS_INNER_H


#include <stdint.h>
#include <stddef.h>
#include <stdbool.h>
#include <unistd.h>
#include <errno.h>
#include <string.h>
#include <comp_ipc.h>
#include <input.h>
#include <dirent.h>
#include <cwidget.h>

#define SET_BG 0x001F1F1Fu

#define SET_NMODES 6

extern uint32_t g_wx;
extern uint32_t g_wy;
extern uint32_t g_ww;
extern uint32_t g_wh;
extern uint32_t g_cols;
extern uint32_t g_rows;
extern uint32_t g_cw;
extern uint32_t g_ch;

extern long g_sel;
extern long g_section;
extern char g_status[128];
extern int g_nrows;

#define SET_NSECTIONS 4

long ui_sidebar_hit(uint32_t x, uint32_t y);
long ui_net_row_at(int cy);
int ui_net_type(uint16_t code);
int ui_net_text_cp(uint32_t cp);
int ui_net_input_at(int cx, int cy);
int ui_save_at(int cx, int cy);
int ui_net_do_save(void);
void ui_net_load(void);
extern long g_net_focus;
extern bool g_net_dhcp;
int ui_div_hit(uint32_t x, uint32_t y);
int ui_drag_to(uint32_t x);

long ui_row_at(int cy);
int ui_apply_at(int cx, int cy);
int ui_do_apply(void);

/* 语言页（ui.c）：加载 /etc/system.cfg、选择并保存 language=en|zh */
extern int g_lang;
void ui_lang_load(void);
void ui_lang_set_remote(int lang);
long ui_lang_at(int cy);
int ui_lang_select(int lang);

/* 时区页（ui.c）：加载 /etc/system.cfg、编辑并保存 timezone=+08:00 */
void ui_tz_load(void);
int ui_tz_input_at(int cx, int cy);
int ui_tz_type(uint16_t code);
int ui_tz_text_cp(uint32_t cp);
int ui_tz_do_save(void);

/* ---- 绘制（ui.c） ---- */
int send_fill(uint32_t x, uint32_t y, uint32_t w, uint32_t h, uint32_t color);
int send_text(uint32_t x, uint32_t y, uint32_t color,
              const char *s, unsigned long n);
int full_redraw(void);

extern int g_cmdfd;
extern int g_evtfd;
extern comp_reader_t g_evtr;
extern uint8_t g_evt_payload[COMP_MAX_PAYLOAD];
extern comp_hdr_t g_evth;

int settings_handshake(void);

#endif
