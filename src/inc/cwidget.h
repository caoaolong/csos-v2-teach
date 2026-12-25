#ifndef CSOS_CWIDGET_H
#define CSOS_CWIDGET_H


#include <stdint.h>

/* ---- 宿主契约：每个用组件库的程序必须提供 ---- */
void cw_fill(uint32_t x, uint32_t y, uint32_t w, uint32_t h, uint32_t color);
void cw_text(uint32_t x, uint32_t y, uint32_t color,
             const char *s, unsigned long n);

/* 通用基础组件（实现见 src/widgets/，逐组件独立文件） */
#include <widgets/panel.h>
#include <widgets/button.h>
#include <widgets/row.h>
#include <widgets/sidebar.h>
#include <widgets/radio.h>
#include <widgets/input.h>
#include <widgets/textarea.h>

#endif
