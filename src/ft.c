// FT812 driver (ft.h). Common code: called from every bank.
#include "ft.h"
#include "ts.h"

typedef struct {
  uint8_t mul, div;
  uint16_t hfp, hs, hbp, hv;
  uint16_t vfp, vs, vbp, vv;
} ft_mode_t;

// f_mul x 8 MHz (FT_CLK of the board) = system clock, / div = pixel clock (ft812sdk modes 0, 4, 7)
static const ft_mode_t modes[] = {
  { 6, 2, 16,  96,  48,  640, 11, 2, 31, 480 },   // 640x480 @57 Hz, 24 MHz pixel clock
  {10, 2, 40, 128,  88,  800,  1, 4, 23, 600 },   // 800x600 @60 Hz, 40 MHz from 80 MHz: 2 render
                                                  // clocks a pixel (x5 / 1 left lines of text out)
  { 8, 1, 24, 136, 160, 1024,  3, 6, 29, 768 },   // 1024x768 @59 Hz, 64 MHz
};

uint16_t ft_w, ft_h;
static uint16_t cmd_wp;            // REG_CMD_WRITE as we last wrote it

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

// the list goes into the ring RAM_CMD (4 KB) at REG_CMD_WRITE, wrapped; REG_CMD_WRITE is moved
// after each piece, so the coprocessor starts on it while the rest is written
void ft_flush(void)
{
  uint8_t *p = (uint8_t *)cl;
  uint16_t n = cl_n * 4, k, room, rp;
  while (n) {
    do {
      rp = ft_rd16(FT_REG_CMD_READ);
      if (rp == 0xFFF) { cl_n = 0; return; }   // coprocessor fault: the list is lost
      room = 4092 - ((cmd_wp - rp) & 4095);
    } while (!room);
    k = n < room ? n : room;
    if (k > 4096 - cmd_wp) k = 4096 - cmd_wp;
    ft_wrmem(FT_RAM_CMD + cmd_wp, p, k);
    cmd_wp = (cmd_wp + k) & 4095;
    ft_wr16(FT_REG_CMD_WRITE, cmd_wp);
    p += k;
    n -= k;
  }
  cl_n = 0;
}

uint8_t ft_idle(void)
{
  return ft_rd16(FT_REG_CMD_READ) == cmd_wp;
}

void ft_c(uint32_t w)
{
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
  ft_c(CMD_TEXT);
  ft_c2(x, y);
  ft_c2(font, opt);
  ft_cstr(s);
}

void ft_button(int16_t x, int16_t y, int16_t w, int16_t h, uint8_t font, uint16_t opt, const char *s)
{
  ft_c(CMD_BUTTON);
  ft_c2(x, y);
  ft_c2(w, h);
  ft_c2(font, opt);
  ft_cstr(s);
}

void ft_progress(int16_t x, int16_t y, int16_t w, int16_t h, uint16_t opt, uint16_t v, uint16_t range)
{
  ft_c(CMD_PROGRESS);
  ft_c2(x, y);
  ft_c2(w, h);
  ft_c2(opt, v);
  ft_c2(range, 0);
}

void ft_number(int16_t x, int16_t y, uint8_t font, uint16_t opt, int32_t n)
{
  ft_c(CMD_NUMBER);
  ft_c2(x, y);
  ft_c2(font, opt);
  ft_c((uint32_t)n);
}

void ft_gradient(int16_t x0, int16_t y0, uint32_t rgb0, int16_t x1, int16_t y1, uint32_t rgb1)
{
  ft_c(CMD_GRADIENT);
  ft_c2(x0, y0);
  ft_c(rgb0);
  ft_c2(x1, y1);
  ft_c(rgb1);
}
