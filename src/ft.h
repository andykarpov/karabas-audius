// FT812 on the SPI of the Z-controller (CS = #77 bit 2). Own small driver: memory and register
// access, the video modes, and a coprocessor command list written into the RAM_CMD ring.
// Addresses and commands after the FT81x datasheet / programming guide (Bridgetek); the mode
// timings are those of the tslabs ft812sdk (pentevo/sdk/ft812sdk/lib/ft812/ft812func.c).
#pragma once
#include <stdint.h>

#define FT_RAM_G        0x000000UL
#define FT_RAM_DL       0x300000UL
#define FT_RAM_CMD      0x308000UL
#define FT_REG_ID       0x302000UL
#define FT_REG_FRAMES   0x302004UL
#define FT_REG_CLOCK    0x302008UL
#define FT_REG_FREQUENCY 0x30200CUL
#define FT_REG_CPURESET 0x302020UL
#define FT_REG_HCYCLE   0x30202CUL
#define FT_REG_HOFFSET  0x302030UL
#define FT_REG_HSIZE    0x302034UL
#define FT_REG_HSYNC0   0x302038UL
#define FT_REG_HSYNC1   0x30203CUL
#define FT_REG_VCYCLE   0x302040UL
#define FT_REG_VOFFSET  0x302044UL
#define FT_REG_VSIZE    0x302048UL
#define FT_REG_VSYNC0   0x30204CUL
#define FT_REG_VSYNC1   0x302050UL
#define FT_REG_DLSWAP   0x302054UL
#define FT_REG_SWIZZLE  0x302064UL
#define FT_REG_CSPREAD  0x302068UL
#define FT_REG_PCLK_POL 0x30206CUL
#define FT_REG_PCLK     0x302070UL
#define FT_REG_GPIOX_DIR 0x302098UL
#define FT_REG_GPIOX    0x30209CUL
#define FT_REG_INT_FLAGS 0x3020A8UL
#define FT_REG_INT_EN   0x3020ACUL
#define FT_REG_INT_MASK 0x3020B0UL
#define FT_REG_ADAPTIVE_FRAMERATE 0x30257CUL
#define FT_REG_CMD_READ 0x3020F8UL
#define FT_REG_CMD_WRITE 0x3020FCUL
#define FT_REG_CMD_DL   0x302100UL
#define FT_REG_MACRO_0  0x3020D8UL
#define FT_REG_MACRO_1  0x3020DCUL
#define FT_REG_CMDB_SPACE 0x302574UL
#define FT_REG_CMDB_WRITE 0x302578UL
#define FT_ID           0x7C

// video modes (index into the table of ft.c)
enum { FT_640X480_60, FT_800X600_60 };

// display list words
#define DL_DISPLAY()              0x00000000UL
#define DL_CLEAR_COLOR_RGB(r,g,b) (0x02000000UL | ((uint32_t)(r) << 16) | ((uint16_t)(g) << 8) | (b))
#define DL_COLOR_RGB(r,g,b)       (0x04000000UL | ((uint32_t)(r) << 16) | ((uint16_t)(g) << 8) | (b))
#define DL_POINT_SIZE(s)          (0x0D000000UL | (s))
#define DL_LINE_WIDTH(w)          (0x0E000000UL | (w))
#define DL_BEGIN(p)               (0x1F000000UL | (p))
#define DL_END()                  0x21000000UL
#define DL_CLEAR(c,s,t)           (0x26000000UL | ((c) << 2) | ((s) << 1) | (t))
#define DL_VERTEX_FORMAT(f)       (0x27000000UL | (f))
#define DL_VERTEX2F(x,y)          (0x40000000UL | ((uint32_t)((x) & 0x7FFF) << 15) | ((y) & 0x7FFF))
#define DL_SCISSOR_XY(x,y)        (0x1B000000UL | ((uint32_t)((x) & 0x7FF) << 11) | ((y) & 0x7FF))
#define DL_SCISSOR_SIZE(w,h)      (0x1C000000UL | ((uint32_t)((w) & 0xFFF) << 12) | ((h) & 0xFFF))
#define DL_MACRO(m)               (0x25000000UL | (m))
#define DL_BITMAP_HANDLE(h)       (0x05000000UL | (h))
#define DL_BITMAP_TRANSFORM_A(a)  (0x15000000UL | ((uint32_t)(a) & 0x1FFFF))
#define DL_BITMAP_TRANSFORM_E(e)  (0x19000000UL | ((uint32_t)(e) & 0x1FFFF))
#define DL_BITMAP_SOURCE(a)       (0x01000000UL | ((a) & 0x3FFFFFUL))
#define DL_BITMAP_LAYOUT(f,s,h)   (0x07000000UL | ((uint32_t)(f) << 19) | ((uint32_t)((s) & 0x3FF) << 9) | ((h) & 0x1FF))
#define DL_BITMAP_SIZE(fi,wx,wy,w,h) (0x08000000UL | ((uint32_t)(fi) << 20) | ((uint32_t)(wx) << 19) | \
                                  ((uint32_t)(wy) << 18) | ((uint32_t)((w) & 0x1FF) << 9) | ((h) & 0x1FF))
#define FT_RGB565                 7
#define DL_VERTEX2II(x,y,h,c)     (0x80000000UL | ((uint32_t)(x) << 21) | ((uint32_t)(y) << 12) | ((h) << 7) | (c))
enum { FT_BITMAPS = 1, FT_POINTS, FT_LINES, FT_LINE_STRIP, FT_EDGE_STRIP_R, FT_EDGE_STRIP_L,
       FT_EDGE_STRIP_A, FT_EDGE_STRIP_B, FT_RECTS };

// coprocessor commands
#define CMD_DLSTART   0xFFFFFF00UL
#define CMD_SWAP      0xFFFFFF01UL
#define CMD_BGCOLOR   0xFFFFFF09UL
#define CMD_FGCOLOR   0xFFFFFF0AUL
#define CMD_GRADIENT  0xFFFFFF0BUL
#define CMD_TEXT      0xFFFFFF0CUL
#define CMD_BUTTON    0xFFFFFF0DUL
#define CMD_PROGRESS  0xFFFFFF0FUL
#define CMD_SPINNER   0xFFFFFF16UL
#define CMD_STOP      0xFFFFFF17UL
#define CMD_NUMBER    0xFFFFFF2EUL
#define CMD_ROMFONT   0xFFFFFF3FUL
#define CMD_LOADIMAGE 0xFFFFFF24UL
#define CMD_SETFONT2  0xFFFFFF3BUL
#define CMD_MEMWRITE  0xFFFFFF1AUL
#define CMD_MEMCPY    0xFFFFFF1DUL
#define CMD_APPEND    0xFFFFFF1EUL
#define OPT_CENTERX   0x0200
#define OPT_CENTERY   0x0400
#define OPT_CENTER    0x0600
#define OPT_RIGHTX    0x0800
#define OPT_FLAT      0x0100

extern uint8_t ft_tries;         // ft_init: clock starts that missed the mode clock (3: all)
extern uint16_t ft_w, ft_h;      // the size of the current mode

void spi_out(const uint8_t *p, uint16_t n);   // crt0.s
void spi_in(uint8_t *p, uint16_t n);

uint8_t ft_init(uint8_t mode);   // 1 if the FT812 answered (REG_ID); the picture is not switched on
uint32_t ft_frames(void);        // monotonic UI time, retained across a video restart
uint8_t ft_wait_frame(uint32_t previous); // bounded even without FT scanout / interrupts
// Last rejected/rebased frame sample; retained until the next anomaly, not overwritten by logs.
typedef struct {
  uint32_t base, first, second;
  uint16_t tick, rejects, rebases;
  uint8_t kind;                  // 1: inconsistent/unavailable read, 2: confirmed new baseline
} ft_frame_diag_t;
extern ft_frame_diag_t ft_frame_diag;
typedef struct {
  uint32_t address;
  uint16_t size, tick, count;
} ft_write_diag_t;
extern ft_write_diag_t ft_write_diag; // last ZX memory write requested, not proof of wire contents
void ft_wr8(uint32_t a, uint8_t v);
void ft_wr16(uint32_t a, uint16_t v);
void ft_wr32(uint32_t a, uint32_t v);
uint8_t ft_rd8(uint32_t a);
uint16_t ft_rd16(uint32_t a);
uint32_t ft_rd32(uint32_t a);
void ft_wrmem(uint32_t a, const void *p, uint16_t n);
void ft_rdmem(uint32_t a, void *p, uint16_t n);
#ifdef FT_FIFO_REPAIR
uint8_t ft_fifo_restart(void); // UI repair only; verified copro reset, no clock/RAM_G reset
#endif
#ifdef FT_READ_AB
// Diagnostic only: bit0 = paced IN, bit1 = preserve/disable IRQ per <=16-byte slice.
extern uint8_t ft_read_mode, ft_read_configured; // configured: 0=none, 1=selected, 2=started
extern uint32_t ft_read_transactions, ft_read_bytes;
#endif

// coprocessor list: words are collected in RAM and sent by ft_flush (also when the list is full)
void ft_c(uint32_t w);                          // a word: a display list command or a parameter
void ft_cmd(uint32_t w);                        // the first word of a coprocessor command
void ft_c2(uint16_t lo, uint16_t hi);          // one word of two halves
void ft_v2f(int16_t x, int16_t y);              // VERTEX2F (faster than ft_c(DL_VERTEX2F(...)))
void ft_cstr(const char *s);                    // a string with its 0, padded to 4
void ft_flush(void);
void ft_drop(void);                             // the words not sent yet are dropped
uint8_t ft_idle(void);                          // 1 when the coprocessor has run every command (a fault, a stall: reset)
uint8_t ft_sync(void);                          // sends the list, waits: 1 if it all ran (else reset)
extern uint8_t ft_faults;                       // coprocessor resets so far
void ft_text(int16_t x, int16_t y, uint8_t font, uint16_t opt, const char *s);
void ft_button(int16_t x, int16_t y, int16_t w, int16_t h, uint8_t font, uint16_t opt, const char *s);
void ft_progress(int16_t x, int16_t y, int16_t w, int16_t h, uint16_t opt, uint16_t v, uint16_t range);
void ft_number(int16_t x, int16_t y, uint8_t font, uint16_t opt, int32_t n);
void ft_gradient(int16_t x0, int16_t y0, uint32_t rgb0, int16_t x1, int16_t y1, uint32_t rgb1);

// a spinner that turns while the Z80 waits (for the ESP, a parse): the display list draws its dots
// with MACRO(0) / MACRO(1) for the bright ones, and ft_busy moves them through REG_MACRO_0 / 1;
// no new display list is needed. ft_spin: on at cx, cy (r 16), drawn in the list being built.
void ft_spin(int16_t cx, int16_t cy, uint32_t dim, uint32_t on, uint32_t half);
void ft_spin_off(void);
void ft_busy(void);                  // call it often in long loops: it moves the spinner
