// Ф1: the skeleton. FT812 800x600 and a test frame redrawn every frame: the name, the frame counters,
// the last key (keyboard of the core), a progress bar, a button drawn by us, and a JPEG decoded by
// CMD_LOADIMAGE (res/test.jpg, 150x150 like an Audius cover; an SPG block in page PG_TESTJPG).
// The widgets of the coprocessor (CMD_BUTTON, CMD_PROGRESS) stop the FT812 of unreal-ng: not used.
#include "ts.h"
#include "ft.h"
#include "kbd.h"
#include "fmt.h"

#define PG_TESTJPG 0x24          // 2 bytes of length, then the JPEG (Makefile)
#define IMG_ADDR   0UL           // the decoded picture in RAM_G (RGB565)

static char line[48];
static uint16_t last_key;
static uint8_t presses, img_ok;

static void load_jpeg(void)
{
  uint16_t n, i;
  uint32_t *p;
  PAGE3(PG_TESTJPG);
  n = *(uint16_t *)WIN3;
  p = (uint32_t *)(WIN3 + 2);
  ft_c(CMD_DLSTART);
  ft_c(CMD_LOADIMAGE);
  ft_c(IMG_ADDR);
  ft_c(0);                         // options: RGB565
  for (i = 0; i < (n + 3) / 4; i++) ft_c(p[i]);
  ft_flush();
  for (i = 0; i < 50000 && !ft_idle(); i++)
    ;
  img_ok = ft_idle();
}

// a progress bar of rectangles with round ends
static void bar(int16_t x, int16_t y, int16_t w, int16_t h, uint16_t v, uint16_t range)
{
  int16_t f = (int16_t)((uint32_t)(w - h) * v / range);
  ft_c(DL_LINE_WIDTH(h * 8));      // the corner radius, 1/16 px: half the height
  ft_c(DL_BEGIN(FT_RECTS));
  ft_c(DL_COLOR_RGB(70, 50, 90));
  ft_c(DL_VERTEX2F(x + h / 2, y + h / 2));
  ft_c(DL_VERTEX2F(x + w - h / 2, y + h / 2));
  ft_c(DL_COLOR_RGB(255, 85, 0));
  ft_c(DL_VERTEX2F(x + h / 2, y + h / 2));
  ft_c(DL_VERTEX2F(x + h / 2 + f, y + h / 2));
  ft_c(DL_END());
}

static void button(int16_t x, int16_t y, int16_t w, int16_t h, const char *s)
{
  ft_c(DL_LINE_WIDTH(8 * 16));     // radius 8 px
  ft_c(DL_BEGIN(FT_RECTS));
  ft_c(DL_COLOR_RGB(255, 85, 0));
  ft_c(DL_VERTEX2F(x + 8, y + 8));
  ft_c(DL_VERTEX2F(x + w - 9, y + h - 9));
  ft_c(DL_END());
  ft_c(DL_COLOR_RGB(255, 255, 255));
  ft_text(x + w / 2, y + h / 2, 28, OPT_CENTER, s);
}

static void frame(void)
{
  uint16_t w = ft_w, h = ft_h, t = ticks;
  ft_c(CMD_DLSTART);
  ft_c(DL_CLEAR_COLOR_RGB(0, 0, 0));
  ft_c(DL_CLEAR(1, 1, 1));
  ft_c(DL_VERTEX_FORMAT(0));       // VERTEX2F in whole pixels
  ft_gradient(0, 0, 0x101828UL, 0, h, 0x3A1C5CUL);

  ft_c(DL_COLOR_RGB(255, 255, 255));
  ft_text(w / 2, 80, 31, OPT_CENTER, "karabas-audius");
  ft_c(DL_COLOR_RGB(170, 180, 200));
  ft_text(w / 2, 130, 27, OPT_CENTER, APP_VERSION " - skeleton, FT812 800x600");

  ft_c(DL_COLOR_RGB(255, 255, 255));
  fmt_u32(fmt_str(line, "FT812 frames: "), ft_rd32(FT_REG_FRAMES));
  ft_text(60, 220, 28, 0, line);
  fmt_u32(fmt_str(line, "Z80 frames: "), t);
  ft_text(60, 260, 28, 0, line);
  if (kbd_ok)
    fmt_str(fmt_u32(fmt_str(fmt_hex16(fmt_str(line, "Last key: "), last_key), " ("), presses), " keys)");
  else
    fmt_str(line, "No PS/2 key buffer");
  ft_text(60, 300, 28, 0, line);
  ft_text(60, 340, 28, 0, img_ok ? "JPEG: decoded" : "JPEG: coprocessor did not finish");

  if (img_ok) {
    ft_c(DL_COLOR_RGB(255, 255, 255));
    ft_c(DL_BITMAP_SOURCE(IMG_ADDR));
    ft_c(DL_BITMAP_LAYOUT(FT_RGB565, 150 * 2, 150));
    ft_c(DL_BITMAP_SIZE(0, 0, 0, 150, 150));
    ft_c(DL_BEGIN(FT_BITMAPS));
    ft_c(DL_VERTEX2F(w - 210, 200));
    ft_c(DL_END());
  }

  bar(60, 420, w - 120, 12, t & 1023, 1023);
  button(w / 2 - 100, 470, 200, 50, "Play");

  ft_c(DL_DISPLAY());
  ft_c(CMD_SWAP);
  ft_flush();
}

void main(void)
{
  uint16_t k, seen;
  TS_BORDER = 0;
  kbd_init();
  if (!ft_init(FT_800X600_60)) {
    TS_BORDER = 2;               // no FT812: red border, stay on the Spectrum screen
    for (;;) __asm__("halt");
  }
  load_jpeg();
  TS_VCONFIG = VID_FT;           // the picture of the FT812
  __asm__("ei");
  seen = ticks;
  for (;;) {
    while ((k = kbd_get()) != K_NONE) { last_key = k; presses++; }
    if (ft_idle()) frame();
    while (ticks == seen) __asm__("halt");
    seen = ticks;
  }
}
