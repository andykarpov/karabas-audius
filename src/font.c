#include <string.h>
#include "ts.h"
#include "ft.h"
#include "font.h"

typedef struct {
  uint32_t metric[2];                // RAM_G address of the two metric blocks
  uint8_t width[256];                // advances of the 256 codes
  uint8_t height;
  uint8_t ok;
} font_t;

static font_t fonts[FONT_COUNT];
static char run[64];              // a run of one handle, in its cells

#define HANDLE(f, half) (1 + 2 * (f) + (half))   // FT812 bitmap handles 1..

// the file of mkfont.py: [low metric block 148 + cells][high block + cells], each padded to 4; the
// pointer field holds the offset of the cells in the file. It is copied page by page into RAM_G,
// the pointers made absolute.
uint8_t font_load(uint8_t f, uint8_t page, uint32_t ram_g)
{
  font_t *ft = &fonts[f];
  uint32_t size, off, hi;
  uint16_t n;
  uint8_t *b;
  PAGE3(page);
  size = *(uint32_t *)WIN3;          // the size (4 bytes) and the file: tools/mkpages.py
  b = WIN3 + 4;
  // the low block: widths, then L4 / stride / width / height / pointer
  memcpy(ft->width, b, 128);
  ft->height = b[140];
  hi = 148 + (uint32_t)b[132] * b[140] * 128;   // the end of the low cells
  hi = (hi + 3) & ~3UL;              // the high block follows, aligned
  for (off = 0; off < size; off += n) {
    uint32_t a = off + 4;            // the file starts 4 bytes into the first page
    n = 0x4000 - (uint16_t)(a & 0x3FFF);
    if (n > size - off) n = (uint16_t)(size - off);
    PAGE3(page + (uint8_t)(a >> 14));
    ft_wrmem(ram_g + off, WIN3 + (a & 0x3FFF), n);
  }
  // the high widths (cell order: code c in cell c - 128, #80 in cell #7F) and both pointers (read
  // back from RAM_G: simpler than across pages)
  ft_rdmem(ram_g + hi, run, 64);
  memcpy(ft->width + 129, run + 1, 63);
  ft_rdmem(ram_g + hi + 64, run, 64);
  memcpy(ft->width + 192, run, 63);
  ft->width[0x80] = run[63];
  ft->width[0xFF] = 0;
  ft_wr32(ram_g + 144, ft_rd32(ram_g + 144) + ram_g);
  ft_wr32(ram_g + hi + 144, ft_rd32(ram_g + hi + 144) + ram_g);
  ft->metric[0] = ram_g;
  ft->metric[1] = ram_g + hi;
  ft->ok = 1;
  return 1;
}

void font_dl(void)
{
  uint8_t f, h;
  for (f = 0; f < FONT_COUNT; f++) {
    if (!fonts[f].ok) continue;
    for (h = 0; h < 2; h++) {
      ft_cmd(CMD_SETFONT2);
      ft_c(HANDLE(f, h));
      ft_c(fonts[f].metric[h]);
      ft_c(0);                       // first character 0 also for the high font (mkfont.py)
    }
  }
}

uint8_t font_height(uint8_t f) { return fonts[f].height; }

uint16_t font_width(uint8_t f, const char *s)
{
  uint16_t w = 0;
  while (*s) w += fonts[f].width[(uint8_t)*s++];
  return w;
}

void font_text(uint8_t f, int16_t x, int16_t y, uint16_t opt, const char *s)
{
  uint8_t half, n;
  if (opt & OPT_CENTERX) x -= font_width(f, s) / 2;
  else if (opt & OPT_RIGHTX) x -= font_width(f, s);
  while (*s) {
    half = (uint8_t)*s >> 7;
    for (n = 0; s[n] && ((uint8_t)s[n] >> 7) == half && n < sizeof run - 1; n++) {
      uint8_t c = (uint8_t)s[n];
      run[n] = half ? (c == 0x80 ? 0x7F : c - 0x80) : c;   // the cells of the high font
    }
    run[n] = 0;
    ft_text(x, y, HANDLE(f, half), 0, run);
    { uint8_t i; for (i = 0; i < n; i++) x += fonts[f].width[(uint8_t)s[i]]; }
    s += n;
  }
}

#define ELLIPSIS ((char)0xB0)            // … in the code page (tools/codepage.py)

char *font_fit(uint8_t f, const char *s, uint16_t maxw, char *d, uint8_t dsize)
{
  const uint8_t *w = fonts[f].width;
  uint16_t x = 0, ew = w[0xB0];
  uint8_t n = 0;
  if (font_width(f, s) <= maxw) {
    for (; s[n] && n < dsize - 1; n++) d[n] = s[n];
    d[n] = 0;
    return d;
  }
  while (s[n] && n < dsize - 2 && x + w[(uint8_t)s[n]] + ew <= maxw) x += w[(uint8_t)s[n]], d[n] = s[n], n++;
  while (n && d[n - 1] == ' ') n--;
  d[n++] = ELLIPSIS;
  d[n] = 0;
  return d;
}

void font_wrap2(uint8_t f, const char *s, uint16_t maxw, char *l1, char *l2, uint8_t dsize)
{
  const uint8_t *w = fonts[f].width;
  uint16_t x = 0;
  uint8_t n = 0, sp = 0;
  l2[0] = 0;
  if (font_width(f, s) <= maxw) { font_fit(f, s, maxw, l1, dsize); return; }
  while (s[n] && n < dsize - 1 && x + w[(uint8_t)s[n]] <= maxw) {
    if (s[n] == ' ') sp = n;
    x += w[(uint8_t)s[n]];
    n++;
  }
  if (sp && s[n]) n = sp;                // break at the last space that fits
  memcpy(l1, s, n);
  l1[n] = 0;
  while (s[n] == ' ') n++;
  font_fit(f, s + n, maxw, l2, dsize);
}
