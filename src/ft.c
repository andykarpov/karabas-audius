// FT812 driver (ft.h). Common code: called from every bank.
#include "ft.h"
#include "ts.h"

typedef struct {
  uint8_t mul, div;
  uint16_t hfp, hs, hbp, hv;
  uint16_t vfp, vs, vbp, vv;
} ft_mode_t;

// f_mul x 8 MHz (FT_CLK of the board, 7.97 MHz from the PLL of the core) = system clock, / div =
// pixel clock. 640x480 at 56 / 2 = 28 MHz (two render clocks a pixel: dense frames are safe; the
// FT812 within its 60 MHz) with the VESA frame (525 lines: 480 + 10 + 2 + 33) and a longer line (888
// clocks: 640 + 24 + 108 + 116): 31.5 kHz, 60 Hz. The 24 MHz modes (48 / 2: 800 x 500 of the old
// firmware boot menu, 762 x 525) gave a monitor no picture through the HDMI of TS-Conf (kg_hdmi_ft of
// the modules makes its pixel clock from the measured FT_CLK: 24, 28, 32, 40 ... MHz); 28 and
// 32 MHz (64 / 2) worked, 2026-11-30. 800x600 VESA at 40 / 1 (one clock a pixel: it drops lines
// of a dense text list; at 80 / 2 the firmware saw dropped pixels).
static const ft_mode_t modes[] = {
  { 7, 2, 24, 108, 116,  640, 10, 2, 33, 480 },   // 640x480 @60 Hz, 28 MHz, 888 x 525
  { 5, 1, 40, 128,  88,  800,  1, 4, 23, 600 },   // 800x600 @60 Hz, 40 MHz, 1056 x 628
};

uint16_t ft_w, ft_h;
uint8_t ft_tries;                  // clock starts that missed the clock of the mode (3: all)
static uint16_t cmd_wp;            // REG_CMD_WRITE as we last wrote it
// a coprocessor at work moves REG_CMD_READ; one that stands still for CMD_STALL_TICKS (2 s, far
// more than a frame or a JPEG takes) with commands left is reset (a stall without #FFF)
#define CMD_STALL_TICKS 100
static uint16_t idle_rp, idle_t;   // REG_CMD_READ at the last ft_idle and since when (0xFFFF: re-arm)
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

// waits n frames of the TS-Conf video (20.48 ms: 448 x 320 at 7 MHz), interrupts on (ticks, crt0.s)
static void wait_ticks(uint8_t n)
{
  uint16_t t;
  __asm__("ei");
  for (t = ticks; (uint16_t)(ticks - t) < n; ) __asm__("halt");
}

// The clock start of the firmware boot menu (karabas-go-firmware lib/ft812, ft_power_up): host
// commands with pauses (SLEEP: the PLL stopped, CLKSEL only works then; CLKEXT may reset the chip;
// ACTIVE: the PLL locks), then REG_ID / REG_CPURESET and the system clock checked against the
// frames of TS-Conf. Sent back to back they may be lost (the SPI of TS-Conf runs at 14 MHz, the FT812
// wants 11 MHz until its clock runs) and the PLL stays at another clock. The Z80 has no PD_N: PWRDOWN / ACTIVE is the reset.
static uint8_t clock_up(uint8_t mul)
{
  uint16_t t;
  uint32_t c, want;
  hcmd(0x43, 0);                   // PWRDOWN
  wait_ticks(2);
  hcmd(0x00, 0);                   // ACTIVE: out of PWRDOWN
  wait_ticks(3);
  hcmd(0x42, 0);                   // SLEEP
  wait_ticks(2);
  hcmd(0x44, 0);                   // CLKEXT: FT_CLK of the board (8 MHz)
  wait_ticks(2);
  hcmd(0x61, mul | (mul * 8 > 42 ? 0x40 : 0));   // CLKSEL: x mul, PLL range 1 above 42 MHz
  wait_ticks(2);
  hcmd(0x00, 0);                   // ACTIVE
  wait_ticks(3);                   // PLL lock
  for (t = 0; ft_rd8(FT_REG_ID) != FT_ID; )
    if (++t == 0) return 0;
  for (t = 0; ft_rd16(FT_REG_CPURESET); )
    if (++t == 0) return 0;
  // REG_CLOCK over 10 frames (204.8 ms): mul x 8 MHz x 0.2048 s = mul x 1638400, within 5 %
  wait_ticks(1);
  c = ft_rd32(FT_REG_CLOCK);
  wait_ticks(10);
  c = ft_rd32(FT_REG_CLOCK) - c;
  want = (uint32_t)mul * 1638400UL;
  return c > want - want / 20 && c < want + want / 20;
}

uint8_t ft_init(uint8_t m)
{
  const ft_mode_t *md = &modes[m];
  // three tries as the firmware; after them the mode is set anyway (an emulator may not count
  // REG_CLOCK), but the FT812 must answer
  for (ft_tries = 0; ft_tries < 3 && !clock_up(md->mul); ft_tries++)
    ;
  if (ft_rd8(FT_REG_ID) != FT_ID || ft_rd16(FT_REG_CPURESET))
    return 0;
  ft_wr32(FT_REG_FREQUENCY, (uint32_t)md->mul * 8000000UL);   // the timers and the audio of the chip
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
  uint16_t n = words * 4, k, rp, last = 0xFFFF, t = ticks, now;
  if (!n) return 1;
  do {
    rp = ft_rd16(FT_REG_CMD_READ);
    if (rp >= 0xFFF) { recover(); return 0; }   // #FFF: a fault; above: not a FIFO pointer
    now = ticks;                   // in one read (ld hl): ticks - t read by bytes can tear at an INT
    if (rp != last) { last = rp; t = now; }
    else if ((uint16_t)(now - t) > CMD_STALL_TICKS) { recover(); return 0; }
  } while (4092 - ((cmd_wp - rp) & 4095) < n);
  k = 4096 - cmd_wp;
  if (k > n) k = n;
  ft_wrmem(FT_RAM_CMD + cmd_wp, p, k);
  if (k < n) ft_wrmem(FT_RAM_CMD, p + k, n - k);
  cmd_wp = (cmd_wp + n) & 4095;
  ft_wr16(FT_REG_CMD_WRITE, cmd_wp);
  idle_rp = 0xFFFF;                // the stall time of ft_idle counts from its next call
  return 1;
}

void ft_flush(void)
{
  send(cl_n);
  cl_n = cl_mark = 0;
}

void ft_drop(void)
{
  cl_n = cl_mark = 0;
}

uint8_t ft_faults;

// a coprocessor fault (REG_CMD_READ = #FFF, e.g. a JPEG it cannot decode) or a stall stops it for
// good: reset it (REG_CPURESET) and its FIFO, so the next display list runs again
static void recover(void)
{
  ft_wr8(FT_REG_CPURESET, 1);
  ft_wr16(FT_REG_CMD_READ, 0);
  ft_wr16(FT_REG_CMD_WRITE, 0);
  ft_wr16(FT_REG_CMD_DL, 0);
  ft_wr8(FT_REG_CPURESET, 0);
  cmd_wp = 0;
  idle_rp = 0xFFFF;
  ft_faults++;
}

uint8_t ft_idle(void)
{
  uint16_t rp = ft_rd16(FT_REG_CMD_READ);
  if (rp >= 0xFFF) { recover(); return 1; }
  if (rp == cmd_wp) return 1;
  if (rp != idle_rp) { idle_rp = rp; idle_t = ticks; }
  else if ((uint16_t)(ticks - idle_t) > CMD_STALL_TICKS) { recover(); return 1; }
  return 0;
}

// the last word of RAM_G: the marker of ft_sync
#define SYNC_ADDR 0xFFFFCUL
#define SYNC_MARK 0x5A5AA5A5UL

// 1: the coprocessor has run every command sent. A streaming command waiting for more data (a
// CMD_LOADIMAGE of a cut JPEG) takes the next words as its data and REG_CMD_READ comes to cmd_wp
// as if all of them ran: a CMD_MEMWRITE of a marker after them shows whether they did. Else (or
// after a fault or a stall) the coprocessor is reset: 0
uint8_t ft_sync(void)
{
  uint8_t f = ft_faults;
  ft_wr32(SYNC_ADDR, 0);
  ft_cmd(CMD_MEMWRITE);
  ft_c(SYNC_ADDR);
  ft_c(4);
  ft_c(SYNC_MARK);
  ft_flush();
  while (!ft_idle())
    ;
  if (ft_faults != f) return 0;
  if (ft_rd32(SYNC_ADDR) == SYNC_MARK) return 1;
  recover();
  return 0;
}

static uint8_t *ft_slot(void);

void ft_c(uint32_t w)
{
  *(uint32_t *)ft_slot() = w;
}

void ft_cmd(uint32_t w)
{
  cl_mark = cl_n == CL_WORDS ? 0 : cl_n;
  if (cl_n == CL_WORDS) ft_flush();
  cl[cl_n++] = w;
}

// the words are built in place, by bytes and halves: a shift of a uint32_t is a slow loop in SDCC
static uint8_t *ft_slot(void)
{
  if (cl_n == CL_WORDS) {
    if (cl_mark && send(cl_mark)) {
      cl_n -= cl_mark;
      memmove(cl, cl + cl_mark, cl_n * 4);
      cl_mark = 0;
    } else ft_flush();
  }
  return (uint8_t *)&cl[cl_n++];
}

void ft_c2(uint16_t lo, uint16_t hi)
{
  uint16_t *w = (uint16_t *)ft_slot();
  w[0] = lo;
  w[1] = hi;
}

// VERTEX2F: 01 x (15 bits) y (15 bits)
void ft_v2f(int16_t x, int16_t y)
{
  uint16_t *w = (uint16_t *)ft_slot();
  w[0] = (x & 1 ? 0x8000 : 0) | ((uint16_t)y & 0x7FFF);    // no shift by 15: a loop in SDCC
  w[1] = 0x4000 | (((uint16_t)x & 0x7FFF) >> 1);
}

void ft_cstr(const char *s)
{
  uint8_t *w, i;
  for (;;) {
    w = ft_slot();
    for (i = 0; i < 4; i++) {
      if (!(w[i] = (uint8_t)*s)) {
        while (++i < 4) w[i] = 0;
        return;
      }
      s++;
    }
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
