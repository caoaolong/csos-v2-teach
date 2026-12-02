#ifndef CSOS_COMP_FONT_H
#define CSOS_COMP_FONT_H

#include <stdint.h>

#define COMP_FONT_W 8
#define COMP_FONT_H 16

const uint8_t *comp_font_glyph(char c);

#endif
