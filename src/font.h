// The UI fonts (tools/mkfont.py, the code page of tools/codepage.py): each size is two FT812 font
// handles, codes 0..127 and 128..255 (a metric block holds 128 glyphs). They live in SPG pages and
// are copied into RAM_G at the start; every display list sets them again (font_dl). Text is drawn in
// runs, one CMD_TEXT per run of codes of one handle; widths come from our copy of the metric blocks.
#pragma once
#include <stdint.h>

#define FONT_XS  0                   // 16 px (res/font16.bin)
#define FONT_S   1                   // 20 px
#define FONT_L   2                   // 28 px bold
#define FONT_T   3                   // 14 px (res/font14.bin)
#define FONT_COUNT 4

uint8_t font_load(uint8_t f, uint8_t page, uint32_t ram_g);   // 1 ok; ram_g: 4-byte aligned
void font_dl(void);                  // CMD_SETFONT2 of every loaded font into the current list
uint16_t font_width(uint8_t f, const char *s);                // pixels of a code page string
uint8_t font_height(uint8_t f);
// a code page string at x, y (top); opt: 0, OPT_CENTERX, OPT_RIGHTX (from ft.h)
void font_text(uint8_t f, int16_t x, int16_t y, uint16_t opt, const char *s);
// s cut to maxw pixels with "…" into d (size dsize); returns d
char *font_fit(uint8_t f, const char *s, uint16_t maxw, char *d, uint8_t dsize);
// s broken into two lines of maxw: the first at a space if one fits, the second cut with "…"
void font_wrap2(uint8_t f, const char *s, uint16_t maxw, char *l1, char *l2, uint8_t dsize);
