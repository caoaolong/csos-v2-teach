#ifndef CSOS_SETTINGS_INNER_H
#define CSOS_SETTINGS_INNER_H

/* settings 内部共享契约：空设置窗口（内容后续迭代）。
 * 照 fm/term 的协议模式：rendezvous 握手 → 私有对 →
 * WIN_GEOM/FOCUS/EXPOSE/CURSOR/CLOSE/FRAME_DONE 全套处理。
 * 大缓冲放 bss（用户栈仅一页），栈帧只留标量。 */

#include <stdint.h>
#include <stddef.h>
#include <unistd.h>
#include <errno.h>
#include <string.h>
#include <comp_ipc.h>
#include <input.h>
#include <dirent.h>
#include <cwidget.h>

#define SET_BG 0x00141418u

/* 候选分辨率档数（ui.c 的 g_modes 与此同步） */
#define SET_NMODES 6

/* ---- 几何（WIN_GEOM 下发） ---- */
extern uint32_t g_wx;
extern uint32_t g_wy;
extern uint32_t g_ww;
extern uint32_t g_wh;
extern uint32_t g_cols;
extern uint32_t g_rows;
extern uint32_t g_cw;
extern uint32_t g_ch;

/* ---- 导航状态（ui.c） ---- */
extern long g_sel; /* 选中行：0..N-1 候选 + N 应用钮 */
extern char g_status[128];
extern int g_nrows; /* 总行数：候选项 + 1 应用行 */

long ui_row_at(int cy);   /* 内容行号（-1=不在行上） */
int ui_apply_at(int cx, int cy); /* 是否落在应用钮上 */
int ui_do_apply(void);    /* 调 modeset；0 成功（重建由 compositor 轮询接管） */

/* ---- 绘制（ui.c） ---- */
int send_fill(uint32_t x, uint32_t y, uint32_t w, uint32_t h, uint32_t color);
int send_text(uint32_t x, uint32_t y, uint32_t color,
              const char *s, unsigned long n);
int full_redraw(void);

/* ---- ipc.c ---- */
extern int g_cmdfd;
extern int g_evtfd;
extern comp_reader_t g_evtr;
extern uint8_t g_evt_payload[COMP_MAX_PAYLOAD];
extern comp_hdr_t g_evth;

int settings_handshake(void);

#endif /* CSOS_SETTINGS_INNER_H */
