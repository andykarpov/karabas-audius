// FT812 driver (ft.h). Common code: called from every bank.
#include "ft.h"
#include "ts.h"

typedef struct {
  uint8_t mul, div;
  uint16_t hfp, hs, hbp, hv;
  uint16_t vfp, vs, vbp, vv;
} ft_mode_t;

// f_mul x 8 MHz (FT_CLK of the board) = system clock, / div = pixel clock. The two modes of the
// boot menu (karabas-go-firmware lib/ft812/ft812.c), the ones the monitors took, the FT812 within its
// 60 MHz: 640x480 at 48 / 2 (two render clocks a pixel: dense frames are safe) with the VESA line and
// 500 lines; 800x600 VESA at 40 / 1 (one clock a pixel: it drops lines of a dense text list; at
// 80 / 2 the firmware saw dropped pixels and stray rectangles).
static const ft_mode_t modes[] = {
  { 6, 2, 16,  96,  48,  640,  2, 2, 16, 480 },   // 640x480 @60 Hz, 24 MHz
  { 5, 1, 40, 128,  88,  800,  1, 4, 23, 600 },   // 800x600 @60 Hz, 40 MHz
};

uint16_t ft_w, ft_h;
static uint16_t cmd_wp;            // REG_CMD_WRITE as we last wrote it
static void recover(void);
#include <string.h>

static uint8_t hdr[4];

static void hcmd(uint8_t c, uint8_t p)       // host command: 3 bytes
{
  SPI_CTRL = SPI_FT_ON;
  SPI_DATA = c;
  SPI_DATA = p;
  SPI_DATA = 0;
  SPI_CTRL = SPI_OFF;
}

static void start_wr(uint32_t a)
{
  SPI_CTRL = SPI_FT_ON;
  SPI_DATA = (uint8_t)(a >> 16) | 0x80;
  SPI_DATA = (uint8_t)(a >> 8);
  SPI_DATA = (uint8_t)a;
}

static void start_rd(uint32_t a)
{
  SPI_CTRL = SPI_FT_ON;
  SPI_DATA = (uint8_t)(a >> 16) & 0x3F;
  SPI_DATA = (uint8_t)(a >> 8);
  SPI_DATA = (uint8_t)a;
  SPI_DATA = 0;                    // the dummy byte
  (void)SPI_DATA;                  // its answer; starts the exchange of the first data byte
}

void ft_wrmem(uint32_t a, const void *p, uint16_t n)
{
  start_wr(a);
  spi_out((const uint8_t *)p, n);
  SPI_CTRL = SPI_OFF;
}

void ft_rdmem(uint32_t a, void *p, uint16_t n)
{
  start_rd(a);
  spi_in((uint8_t *)p, n);
  SPI_CTRL = SPI_OFF;
}

void ft_wr8(uint32_t a, uint8_t v) { ft_wrmem(a, &v, 1); }
void ft_wr16(uint32_t a, uint16_t v) { ft_wrmem(a, &v, 2); }
void ft_wr32(uint32_t a, uint32_t v) { ft_wrmem(a, &v, 4); }
uint8_t ft_rd8(uint32_t a) { ft_rdmem(a, hdr, 1); return hdr[0]; }
uint16_t ft_rd16(uint32_t a) { ft_rdmem(a, hdr, 2); return *(uint16_t *)hdr; }
uint32_t ft_rd32(uint32_t a) { ft_rdmem(a, hdr, 4); return *(uint32_t *)hdr; }

uint8_t ft_init(uint8_t m)
{
  const ft_mode_t *md = &modes[m];
  uint16_t t;
  hcmd(0x43, 0);                   // PWRDOWN
  hcmd(0x00, 0);                   // ACTIVE
  hcmd(0x42, 0);                   // SLEEP
  hcmd(0x44, 0);                   // CLKEXT: FT_CLK of the board
  hcmd(0x61, md->mul | 0x40);      // CLKSEL: x mul, PLL range 1
  hcmd(0x00, 0);                   // ACTIVE
  hcmd(0x68, 0);                   // RST_PULSE
  for (t = 0; ft_rd8(FT_REG_ID) != FT_ID; )
    if (++t == 0) return 0;
  for (t = 0; ft_rd16(FT_REG_CPURESET); )
    if (++t == 0) return 0;
  ft_wr16(FT_REG_HCYCLE, md->hfp + md->hs + md->hbp + md->hv);
  ft_wr16(FT_REG_HOFFSET, md->hfp + md->hs + md->hbp);
  ft_wr16(FT_REG_HSYNC0, md->hfp);
  ft_wr16(FT_REG_HSYNC1, md->hfp + md->hs);
  ft_wr16(FT_REG_VCYCLE, md->vfp + md->vs + md->vbp + md->vv);
  ft_wr16(FT_REG_VOFFSET, md->vfp + md->vs + md->vbp - 1);
  ft_wr16(FT_REG_VSYNC0, md->vfp - 1);
  ft_wr16(FT_REG_VSYNC1, md->vfp + md->vs - 1);
  ft_wr8(FT_REG_SWIZZLE, 0);
  ft_wr8(FT_REG_PCLK_POL, 0);
  ft_wr8(FT_REG_CSPREAD, 0);
  ft_wr16(FT_REG_HSIZE, md->hv);
  ft_wr16(FT_REG_VSIZE, md->vv);
  ft_w = md->hv;
  ft_h = md->vv;
  {
    static const uint32_t dl[3] = { DL_CLEAR_COLOR_RGB(0, 0, 0), DL_CLEAR(1, 1, 1), DL_DISPLAY() };
    ft_wrmem(FT_RAM_DL, dl, sizeof dl);
  }
  ft_wr8(FT_REG_DLSWAP, 2);        // at the frame
  ft_wr8(FT_REG_ADAPTIVE_FRAMERATE, 0);
  ft_wr32(FT_REG_GPIOX_DIR, 1UL << 15);                                // DISP an output
  ft_wr32(FT_REG_GPIOX, (1UL << 15) | (1UL << 12) | (1UL << 9));      // DISP on, drive, INT push-pull
  ft_wr8(FT_REG_PCLK, md->div);    // the pixel clock starts here
  ft_wr8(FT_REG_INT_MASK, 1);      // SWAP
  ft_wr8(FT_REG_INT_EN, 1);
  cmd_wp = ft_rd16(FT_REG_CMD_WRITE);
  return 1;
}

// ---- coprocessor list

#define CL_WORDS 256
static uint32_t cl[CL_WORDS];
static uint16_t cl_n;              // words in cl
static uint16_t cl_mark;           // where the command being added starts (ft_cmd)

// words of cl into the ring RAM_CMD (4 KB) at REG_CMD_WRITE: it waits for room for all of them,
// writes them (in two parts at the end of the ring) and moves REG_CMD_WRITE once, so the
// coprocessor never sees a part of a command (unreal-ng then read a string past the end: faults)
// 0: the coprocessor had a fault (it was reset; the words are dropped)
static uint8_t send(uint16_t words)
{
  uint8_t *p = (uint8_t *)cl;
  uint16_t n = words * 4, k, rp;
  if (!n) return 1;
  do {
    rp = ft_rd16(FT_REG_CMD_READ);
    if (rp == 0xFFF) { recover(); return 0; }
  } while (4092 - ((cmd_wp - rp) & 4095) < n);
  k = 4096 - cmd_wp;
  if (k > n) k = n;
  ft_wrmem(FT_RAM_CMD + cmd_wp, p, k);
  if (k < n) ft_wrmem(FT_RAM_CMD, p + k, n - k);
  cmd_wp = (cmd_wp + n) & 4095;
  ft_wr16(FT_REG_CMD_WRITE, cmd_wp);
  return 1;
}

void ft_flush(void)
{
  send(cl_n);
  cl_n = cl_mark = 0;
}

uint8_t ft_faults;

// a coprocessor fault (REG_CMD_READ = #FFF, e.g. a JPEG it cannot decode) stops it for good: reset
// it (REG_CPURESET) and its FIFO, so the next display list runs again
static void recover(void)
{
  ft_wr8(FT_REG_CPURESET, 1);
  ft_wr16(FT_REG_CMD_READ, 0);
  ft_wr16(FT_REG_CMD_WRITE, 0);
  ft_wr16(FT_REG_CMD_DL, 0);
  ft_wr8(FT_REG_CPURESET, 0);
  cmd_wp = 0;
  ft_faults++;
}

uint8_t ft_idle(void)
{
  uint16_t rp = ft_rd16(FT_REG_CMD_READ);
  if (rp == 0xFFF) { recover(); return 1; }
  return rp == cmd_wp;
}

void ft_c(uint32_t w)
{
  if (cl_n == CL_WORDS) {
    if (cl_mark && send(cl_mark)) {   // send the whole commands, keep the one being added
      cl_n -= cl_mark;
      memmove(cl, cl + cl_mark, cl_n * 4);
      cl_mark = 0;
    } else ft_flush();             // one command longer than the list (image data): in parts;
                                   // or a fault: all dropped
  }
  cl[cl_n++] = w;
}

void ft_cmd(uint32_t w)
{
  cl_mark = cl_n == CL_WORDS ? 0 : cl_n;
  if (cl_n == CL_WORDS) ft_flush();
  cl[cl_n++] = w;
}

void ft_c2(uint16_t lo, uint16_t hi)
{
  ft_c(((uint32_t)hi << 16) | lo);
}

void ft_cstr(const char *s)
{
  uint32_t w;
  uint8_t i;
  for (;;) {
    w = 0;
    for (i = 0; i < 4; i++) {
      w |= (uint32_t)(uint8_t)*s << (8 * i);
      if (!*s) { ft_c(w); return; }
      s++;
    }
    ft_c(w);
  }
}

void ft_text(int16_t x, int16_t y, uint8_t font, uint16_t opt, const char *s)
{
  ft_cmd(CMD_TEXT);
  ft_c2(x, y);
  ft_c2(font, opt);
  ft_cstr(s);
}

void ft_button(int16_t x, int16_t y, int16_t w, int16_t h, uint8_t font, uint16_t opt, const char *s)
{
  ft_cmd(CMD_BUTTON);
  ft_c2(x, y);
  ft_c2(w, h);
  ft_c2(font, opt);
  ft_cstr(s);
}

void ft_progress(int16_t x, int16_t y, int16_t w, int16_t h, uint16_t opt, uint16_t v, uint16_t range)
{
  ft_cmd(CMD_PROGRESS);
  ft_c2(x, y);
  ft_c2(w, h);
  ft_c2(opt, v);
  ft_c2(range, 0);
}

void ft_number(int16_t x, int16_t y, uint8_t font, uint16_t opt, int32_t n)
{
  ft_cmd(CMD_NUMBER);
  ft_c2(x, y);
  ft_c2(font, opt);
  ft_c((uint32_t)n);
}

void ft_gradient(int16_t x0, int16_t y0, uint32_t rgb0, int16_t x1, int16_t y1, uint32_t rgb1)
{
  ft_cmd(CMD_GRADIENT);
  ft_c2(x0, y0);
  ft_c(rgb0);
  ft_c2(x1, y1);
  ft_c(rgb1);
}

// ---- the spinner (ft.h)

static const int8_t spx[8] = { 0, 11, 16, 11, 0, -11, -16, -11 };
static const int8_t spy[8] = { -16, -11, 0, 11, 16, 11, 0, -11 };
static int16_t spin_x, spin_y;
static uint8_t spin_on, spin_k;
static uint16_t spin_t;

static uint32_t spin_v(uint8_t k)
{
  return DL_VERTEX2F(spin_x + spx[k & 7], spin_y + spy[k & 7]);
}

void ft_busy(void)
{
  if (!spin_on || (uint16_t)(ticks - spin_t) < 4) return;
  spin_t = ticks;
  spin_k = (spin_k + 1) & 7;
  ft_wr32(FT_REG_MACRO_0, spin_v(spin_k));
  ft_wr32(FT_REG_MACRO_1, spin_v(spin_k + 7));
}

void ft_spin(int16_t cx, int16_t cy, uint32_t dim, uint32_t on, uint32_t half)
{
  uint8_t i;
  spin_x = cx;
  spin_y = cy;
  ft_wr32(FT_REG_MACRO_0, spin_v(spin_k));
  ft_wr32(FT_REG_MACRO_1, spin_v(spin_k + 7));
  spin_on = 1;
  ft_c(DL_POINT_SIZE(5 * 16));
  ft_c(DL_BEGIN(FT_POINTS));
  ft_c(0x04000000UL | dim);
  for (i = 0; i < 8; i++) ft_c(spin_v(i));
  ft_c(0x04000000UL | half);
  ft_c(DL_MACRO(1));
  ft_c(0x04000000UL | on);
  ft_c(DL_MACRO(0));
  ft_c(DL_END());
}

void ft_spin_off(void) { spin_on = 0; }
