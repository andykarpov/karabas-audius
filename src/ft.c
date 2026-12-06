// FT812 driver (ft.h). Common code: called from every bank.
#include "ft.h"
#include "ts.h"
#include "spi_guard.h"
#ifdef AUDIO_BUS_DIAG
#include "video.h"
#endif
#if defined(FT_FIFO_READ5) && (!defined(FT_FIFO_VERIFY) || defined(AUDIO_FPGA_ONLY))
#error FT_FIFO_READ5 requires FIFO verification with the mixed direct-ESP path
#endif
#if defined(FT_FIFO_REPAIR) && (!defined(FT_FIFO_READ5) || defined(FT_READ_AB))
#error FT_FIFO_REPAIR requires the mixed READ5 build, not FPGA-only read A/B
#endif
#if defined(FT_FIFO_LOOP) && !defined(FT_FIFO_REPAIR)
#error FT_FIFO_LOOP requires FT_FIFO_REPAIR
#endif

uint8_t spi_guard;
handoff_diag_t handoff_diag;
volatile uint8_t irq_on;          // IRQ_START has run (ts.h)
#ifdef AUDIO_FPGA_ONLY
#if !defined(AUDIO_BUS_DIAG) || !defined(FT_FIFO_VERIFY)
#error AUDIO_FPGA_ONLY requires the sticky diagnostic and FIFO verification
#endif
uint32_t ft_verified_bytes;
uint16_t ft_verified_batches;
#endif
#ifdef FT_READ_AB
#ifndef AUDIO_FPGA_ONLY
#error FT_READ_AB requires AUDIO_FPGA_ONLY
#endif
uint8_t ft_read_mode, ft_read_configured;
uint32_t ft_read_transactions, ft_read_bytes;
void spi_in_paced(uint8_t *p, uint16_t n);
#endif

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
static uint16_t idle_polls;
static uint32_t frame_raw, frame_total;
ft_frame_diag_t ft_frame_diag;
ft_write_diag_t ft_write_diag;
static void recover(void);
static void reset_fifo(void);
#include <string.h>

#ifdef FT_FIFO_VERIFY
#ifndef AUDIO_BUS_DIAG
#error FT_FIFO_VERIFY requires the first-fault diagnostic build
#endif
ft_fifo_diag_t ft_fifo_diag;

// Diagnostic only: never repair by writing. The optional READ5 build accepts
// the first matching reread; otherwise preserve the source/five failed samples.
static uint8_t verify_written(uint32_t address, const uint8_t *source,
                             uint16_t size, uint8_t kind,
                             uint16_t old_wp, uint16_t next_wp)
{
  ft_fifo_diag.kind = kind;
  ft_fifo_diag.old_wp = old_wp;
  ft_fifo_diag.next_wp = next_wp;
  while (size) {
    uint8_t n = size > sizeof ft_fifo_diag.expected ? sizeof ft_fifo_diag.expected : size;
    ft_fifo_diag.address = address;
    ft_fifo_diag.size = n;
    memcpy(ft_fifo_diag.expected, source, n);
    ft_rdmem(address, ft_fifo_diag.first, n);
    if (memcmp(ft_fifo_diag.expected, ft_fifo_diag.first, n)) {
#ifdef FT_FIFO_READ5
      if (!video_fifo_retry5()) { // first correct reread accepts; only five bad reads stop
#ifdef FT_FIFO_REPAIR
        video_fifo_fault();     // quarantine; UI drops the entire frame before reset
#else
        recover();
#endif
        return 0;
      }
#else
      ft_rdmem(address, ft_fifo_diag.second, n);
      video_fifo_mismatch();       // UART only; emits original and both reads
      recover();                  // first-fault snapshots, then sticky #82
      return 0;
#endif
    }
    address += n; source += n; size -= n;
  }
  return 1;
}
#endif

static uint8_t hdr[4];

static void hcmd(uint8_t c, uint8_t p)       // host command: 3 bytes
{
  if (spi_guard) return;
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
  if (spi_guard) return;
  ft_write_diag.address = a;
  ft_write_diag.size = n;
  ft_write_diag.tick = ticks;
  ++ft_write_diag.count;
  start_wr(a);
  spi_out((const uint8_t *)p, n);
  SPI_CTRL = SPI_OFF;
}

#if defined(FT_READ_AB) || defined(FT_FIFO_REPAIR)
static void read_slice(uint32_t a, uint8_t *p, uint16_t n)
{
  start_rd(a);
#ifdef FT_READ_AB
  if (ft_read_mode & 1) spi_in_paced(p, n);
  else spi_in(p, n);
#else
  spi_in(p, n);                  // fixed mode 2: original INIR, no pacing/SCK change
#endif
  SPI_CTRL = SPI_OFF;
}

// Interrupts off (IRQ_OFF / IRQ_ON of ts.h, not __critical). No FIFO polling, UART or banked
// code here: the entire CS/header/dummy/payload/CS interval is <=16 bytes.
static void read_slice_atomic(uint32_t a, uint8_t *p, uint16_t n)
{
  IRQ_OFF();
  read_slice(a, p, n);
  IRQ_ON();
}
#endif

void ft_rdmem(uint32_t a, void *p, uint16_t n)
{
  if (spi_guard) { memset(p, 0xFF, n); return; }
#if defined(FT_READ_AB) || defined(FT_FIFO_REPAIR)
  while (n) {
    uint16_t k = n > 16 ? 16 : n;
#ifdef FT_READ_AB
    if (ft_read_mode & 2) read_slice_atomic(a, p, k);
    else read_slice(a, p, k);
    ++ft_read_transactions;
    ft_read_bytes += k;           // payload only, not SPI header/dummy clocks
#else
    read_slice_atomic(a, p, k);
#endif
    a += k; p = (uint8_t *)p + k; n -= k;
  }
#else
  start_rd(a);
  spi_in((uint8_t *)p, n);
  SPI_CTRL = SPI_OFF;
#endif
}

void ft_wr8(uint32_t a, uint8_t v) { ft_wrmem(a, &v, 1); }
void ft_wr16(uint32_t a, uint16_t v) { ft_wrmem(a, &v, 2); }
void ft_wr32(uint32_t a, uint32_t v) { ft_wrmem(a, &v, 4); }
uint8_t ft_rd8(uint32_t a) { ft_rdmem(a, hdr, 1); return hdr[0]; }
uint16_t ft_rd16(uint32_t a) { ft_rdmem(a, hdr, 2); return *(uint16_t *)hdr; }
uint32_t ft_rd32(uint32_t a) { ft_rdmem(a, hdr, 4); return *(uint32_t *)hdr; }

// waits n frames of the TS-Conf video (20.48 ms: 448 x 320 at 7 MHz), interrupts on (ticks, crt0.s)
static uint8_t wait_ticks(uint8_t n)
{
  uint16_t t, budget;
  IRQ_START();
  while (n--) {
    t = ticks;
    budget = 0xFFFF;
    // No HALT: even a missing interrupt must eventually return to the caller.
    while (ticks == t) if (!--budget) return 0;
  }
  return 1;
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
  if (!wait_ticks(2)) return 0;
  hcmd(0x00, 0);                   // ACTIVE: out of PWRDOWN
  if (!wait_ticks(3)) return 0;
  hcmd(0x42, 0);                   // SLEEP
  if (!wait_ticks(2)) return 0;
  hcmd(0x44, 0);                   // CLKEXT: FT_CLK of the board (8 MHz)
  if (!wait_ticks(2)) return 0;
  hcmd(0x61, mul | (mul * 8 > 42 ? 0x40 : 0));   // CLKSEL: x mul, PLL range 1 above 42 MHz
  if (!wait_ticks(2)) return 0;
  hcmd(0x00, 0);                   // ACTIVE
  if (!wait_ticks(3)) return 0;     // PLL lock
  for (t = 0; ft_rd8(FT_REG_ID) != FT_ID; )
    if (++t == 0) return 0;
  for (t = 0; ft_rd16(FT_REG_CPURESET); )
    if (++t == 0) return 0;
  // REG_CLOCK over 10 frames (204.8 ms): mul x 8 MHz x 0.2048 s = mul x 1638400, within 5 %
  if (!wait_ticks(1)) return 0;
  c = ft_rd32(FT_REG_CLOCK);
  if (!wait_ticks(10)) return 0;
  c = ft_rd32(FT_REG_CLOCK) - c;
  want = (uint32_t)mul * 1638400UL;
  return c > want - want / 20 && c < want + want / 20;
}

uint8_t ft_init(uint8_t m)
{
  const ft_mode_t *md = &modes[m];
  if (spi_guard) return 0;
  // three tries as the firmware; after them the mode is set anyway (an emulator may not count
  // REG_CLOCK), but the FT812 must answer
  for (ft_tries = 0; ft_tries < 3 && !clock_up(md->mul); ft_tries++)
    ;
  if (ft_rd8(FT_REG_ID) != FT_ID || ft_rd16(FT_REG_CPURESET))
    return 0;
  ft_wr8(FT_REG_PCLK, 0);          // apply the complete timing before restarting scanout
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
  reset_fifo();                   // normal startup, not a detected runtime fault
  ft_drop();
  frame_raw = ft_rd32(FT_REG_FRAMES); // preserve the UI's monotonic clock across FT resets
  return 1;
}

uint32_t ft_frames(void)
{
  uint32_t raw, second, delta;
  if (spi_guard) return frame_total;
  raw = ft_rd32(FT_REG_FRAMES);
  if (raw == frame_raw && raw != 0xFFFFFFFFUL) return frame_total;
  // Confirm a changed count in a separate SPI transaction. A single corrupt
  // forward read used to poison frame_raw and cause a false half-second stall.
  second = ft_rd32(FT_REG_FRAMES);
  if (raw == 0xFFFFFFFFUL || second == 0xFFFFFFFFUL || second - raw > 1) {
    ++ft_frame_diag.rejects;
    ft_frame_diag.kind = 1;
  } else {
    delta = second - frame_raw;
    if (delta < 65536UL) {
      frame_total += delta;
      frame_raw = second;
      return frame_total;
    }
    // Two consistent reads below the old baseline mean a reset or an earlier
    // poisoned baseline. Rebase without moving UI time backwards, then resume
    // counting NEW frames; never wait for the physical counter to catch up.
    ++ft_frame_diag.rebases;
    ft_frame_diag.kind = 2;
  }
  ft_frame_diag.base = frame_raw;
  ft_frame_diag.first = raw;
  ft_frame_diag.second = second;
  ft_frame_diag.tick = ticks;
  if (ft_frame_diag.kind == 2) frame_raw = second;
  return frame_total;
}

uint8_t ft_wait_frame(uint32_t previous)
{
  uint16_t t = ticks, now, budget;
  for (;;) {
    if (ft_frames() != previous) return 1;
    now = ticks;
    if ((uint16_t)(now - t) >= 25) return 0;
    // Pace register reads by the independent TS frame as the old HALT did,
    // without flooding the suspect SPI link or sleeping forever without IRQ.
    budget = 0xFFFF;
    while (ticks == now) if (!--budget) return 0;
  }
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
  uint16_t n = words * 4, k, rp, last = 0xFFFF, t = ticks, now, budget = 0xFFFF;
#ifdef FT_FIFO_VERIFY
  uint16_t old_wp = cmd_wp, next_wp = (cmd_wp + n) & 4095;
#endif
  if (!n) return 1;
  do {
    if (!--budget) { recover(); return 0; }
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
#ifdef FT_FIFO_VERIFY
  // Both parts are still UNPUBLISHED. A damaged payload must never advance WP.
  if (!verify_written(FT_RAM_CMD + cmd_wp, p, k, 1, old_wp, next_wp)) return 0;
  if (k < n && !verify_written(FT_RAM_CMD, p + k, n - k, 1, old_wp, next_wp)) return 0;
#endif
  cmd_wp = (cmd_wp + n) & 4095;
  ft_wr16(FT_REG_CMD_WRITE, cmd_wp);
#ifdef FT_FIFO_VERIFY
  // This detects a damaged publication too, but cannot undo its execution.
  if (!verify_written(FT_REG_CMD_WRITE, (const uint8_t *)&cmd_wp, 2, 2, old_wp, next_wp)) return 0;
#endif
#ifdef AUDIO_FPGA_ONLY
  ft_verified_bytes += n; // only fully verified and published payloads
  ++ft_verified_batches;
#endif
  idle_rp = 0xFFFF;                // the stall time of ft_idle counts from its next call
  idle_polls = 0;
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
#ifdef AUDIO_BUS_DIAG
  if (!spi_guard) (void)video_restore(VIDEO_CONTENT);
#else
  reset_fifo();
#endif
}

static void reset_fifo(void)
{
  if (spi_guard) return;
  ft_wr8(FT_REG_CPURESET, 1);
  ft_wr16(FT_REG_CMD_READ, 0);
  ft_wr16(FT_REG_CMD_WRITE, 0);
  ft_wr16(FT_REG_CMD_DL, 0);
  ft_wr8(FT_REG_CPURESET, 0);
  cmd_wp = 0;
  idle_rp = 0xFFFF;
  idle_polls = 0;
  ft_faults++;
}

#ifdef FT_FIFO_REPAIR
uint8_t ft_fifo_restart(void)
{
  if (spi_guard || video_fifo_state != 2) return 0;
  // Never touch FIFO pointers until the reset assertion is read back.
  // Any mismatch returns to the caller. It must not publish/replay old data.
  ft_wr8(FT_REG_CPURESET, 1);
  if (ft_rd8(FT_REG_CPURESET) != 1 || ft_rd8(FT_REG_CPURESET) != 1) return 0;
  ft_wr16(FT_REG_CMD_READ, 0);
  ft_wr16(FT_REG_CMD_WRITE, 0);
  ft_wr16(FT_REG_CMD_DL, 0);
  if (ft_rd16(FT_REG_CMD_READ) || ft_rd16(FT_REG_CMD_READ) ||
      ft_rd16(FT_REG_CMD_WRITE) || ft_rd16(FT_REG_CMD_WRITE) ||
      ft_rd16(FT_REG_CMD_DL) || ft_rd16(FT_REG_CMD_DL)) return 0;
  ft_wr8(FT_REG_CPURESET, 0);
  if (ft_rd8(FT_REG_CPURESET) || ft_rd8(FT_REG_CPURESET)) return 0;
  cmd_wp = 0;
  idle_rp = 0xFFFF; idle_polls = 0;
  ft_drop();
  return 1;
}
#endif

uint8_t ft_idle(void)
{
  uint16_t rp = ft_rd16(FT_REG_CMD_READ);
  if (rp >= 0xFFF) { recover(); return 1; }
  if (rp == cmd_wp) { idle_polls = 0; return 1; }
  if (++idle_polls == 0xFFFF) { recover(); return 1; }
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
  if (spi_guard) return 0;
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
