#include <string.h>
#include "ts.h"
#include "ft.h"
#include "zifi32.h"
#include "spi_guard.h"
#include "video.h"

#define CS_ON   0x13           // bit 4: ESP; bit 0 stays 1 (0 hands the bus to the ESP), bit 1: SD off
#define CS_OFF  0x03

#define C_WR_REGS 0x01
#define C_RD_REGS 0x02
#define C_WR_DATA 0x03
#define C_RD_DATA 0x04
#define C_W_END   0x07
#define C_R_END   0x08
#define PIECE     0x4000

#define R_COMMAND 0x00
#define R_STATUS  0x01
#define R_STR     0x02         // STRING_TYPE / STRING_SIZE, API, NETSTATE
#define R_STRDATA 0x03         // STRING_DATA, FEAT
#define R_SIZE    0x03         // DATA_SIZE (4)
#define R_OFFSET  0x07         // DATA_OFFSET (4)
#define R_HANDLE  0x0B
#define R_HTTP_ERR 0x0C        // HTTP_ASYNC_POLL: the error of a failed job
#define R_OWN_IP  0x30

#define S_IDLE    0x00
#define S_READY   0x01
#define S_BUSY    0x02
#define S_M2S     0x03
#define S_S2M     0x04

#define CMD_GET_INFO_STR 0x01
#define CMD_GET_VER      0x02
#define CMD_VFS_STATE    0x2E   // new in the firmware 2026.12.06-ft: the probe of it (fw_new)
#define CMD_NETSTATE     0x11
#define CMD_AP_NAME      0x13
#define CMD_AP_PWD       0x14
#define CMD_AP_CONNECT   0x16
#define CMD_SET_URL      0x18
#define CMD_GET_IP       0x19
#define CMD_HTTP_GET     0x20
#define CMD_HTTP_ASYNC_START  0x30
#define CMD_HTTP_ASYNC_POLL   0x31
#define CMD_HTTP_ASYNC_CANCEL 0x32
#define CMD_HTTP_ASYNC_INFO   0x33
#define CMD_READ_OBJECT  0xE2
#define CMD_AUDIO_FLUSH  0x93
#define CMD_AUDIO_PAUSE  0x94
#define CMD_AUDIO_VOLUME 0x95
#define CMD_AUDIO_STOP   0x96
#define CMD_AUDIO_STATE  0x97
#define CMD_AUDIO_URL    0x98
#define CMD_AUDIO_URL_FILE 0x9A
#define CMD_AUDIO_VIS    0x9B   // the spectrum (Korochinskiy PR #9): 16 bands, peaks L / R, flags, seq at R_AUDIO_STATE
#define R_AUDIO_FORMAT   0x02
#define R_AUDIO_STATE    0x10
#define CMD_DELETE_OBJ   0xE3
#define CMD_MAKE_OBJ     0xE0
#define CMD_WRITE_OBJ    0xE1
#define CMD_LOAD_ELF     0xD0
#define CMD_RUN_FUNC3_API 0xD6
#define OBJ_ELF          3
#define R_TYPE           0x02
#define R_FUNC           0x02
#define R_ARG            0x03
#define R_RETVAL         0x07
#define R_ARR1           0x0C
#define R_ARR2           0x0D
#define R_ARR3           0x0E
#define R_LIB            0x0F

static uint8_t last_status;
static uint8_t asset_lib, asset_ok;
// the firmware 2026.12.06-ft (Korochinskiy) or newer: AUDIO_GET_VIS as a sideband during a GET and
// ft_ramg_write for the cover ELF. Its API / feature versions are those of the older one: it is
// known by VFS_SERVER_STATE (0x2E), which it answers READY and an older one ESP_ERR_INV_COMMAND.
// An older firmware runs a command sent during a GET (set_status(BUSY) frees its gate) and its
// STATUS takes the place of the one of the GET; the ELF loads there but can not write RAM_G.
static uint8_t fw_new;
static uint8_t http_async;
static uint8_t wait(uint16_t timeout, uint8_t also);
static uint8_t result(uint8_t s);
static uint8_t run(uint8_t c, uint16_t timeout);
static void guard(void);

static uint8_t rd8(uint8_t reg)
{
  uint8_t v;
  if (spi_guard) return 0xF0;
  SPI_CTRL = CS_ON;
  SPI_DATA = C_RD_REGS;
  SPI_DATA = reg;
  (void)SPI_DATA;
  (void)SPI_DATA;
  v = SPI_DATA;
  SPI_CTRL = CS_OFF;
  return v;
}

static void rd(uint8_t reg, uint8_t *p, uint8_t n)
{
  if (spi_guard) { memset(p, 0xFF, n); return; }
  SPI_CTRL = CS_ON;
  SPI_DATA = C_RD_REGS;
  SPI_DATA = reg;
  (void)SPI_DATA;
  (void)SPI_DATA;
  while (n--) *p++ = SPI_DATA;
  SPI_CTRL = CS_OFF;
}

static void wr(uint8_t reg, const uint8_t *p, uint8_t n)
{
  if (spi_guard) return;
  SPI_CTRL = CS_ON;
  SPI_DATA = C_WR_REGS;
  SPI_DATA = reg;
  (void)SPI_DATA;
  while (n--) SPI_DATA = *p++;
  SPI_CTRL = CS_OFF;
}

static void wr32(uint8_t reg, uint32_t v)
{
  wr(reg, (const uint8_t *)&v, 4);   // little endian, as the registers
}

static uint32_t rd32(uint8_t reg)
{
  uint32_t v;
  rd(reg, (uint8_t *)&v, 4);
  return v;
}

static void cmd(uint8_t c)
{
  uint8_t b[2];
  b[0] = c;
  b[1] = S_IDLE;
  wr(R_COMMAND, b, 2);
}

static void end_xfer(uint8_t c)
{
  if (spi_guard) return;
  SPI_CTRL = CS_ON;
  SPI_DATA = c;
  (void)SPI_DATA;
  SPI_CTRL = CS_OFF;
}

static uint8_t make_obj(uint32_t size, uint8_t type, uint8_t *handle)
{
  uint8_t b[5], r;
  b[0] = type; memcpy(b + 1, &size, 4); wr(R_TYPE, b, 5);
  if ((r = run(CMD_MAKE_OBJ, 100))) return r;
  *handle = rd8(R_HANDLE);
  return ZF_OK;
}

static uint8_t write_obj(uint8_t handle, uint32_t off, const uint8_t *p, uint16_t n)
{
  uint8_t s, pad;
  wr32(R_SIZE, n); wr32(R_OFFSET, off); wr(R_HANDLE, &handle, 1);
  cmd(CMD_WRITE_OBJ);
  s = wait(100, 0xFF);
  if (s != S_M2S) return result(s);
  SPI_CTRL = CS_ON; SPI_DATA = C_WR_DATA; (void)SPI_DATA; (void)SPI_DATA;
  spi_out(p, n);
  for (pad = (uint8_t)(-n & 3); pad; --pad) SPI_DATA = 0;
  SPI_CTRL = CS_OFF; end_xfer(C_W_END);
  return result(wait(100, S_M2S));
}

#ifdef AUDIO_FPGA_ONLY
// Isolated hardware diagnostic: no ELF load/run and no ESP->FT ownership.
// Even an accidental direct call must not send D6/F2 or release SPI.
uint8_t zf_asset_init(void) BANKED { return ZF_ERROR; }
uint8_t zf_asset_ready(void) BANKED { return 0; }
uint8_t zf_asset_cover(uint8_t h, uint32_t size) BANKED
{
  (void)h; (void)size;
  return ZF_ERROR;
}
#else
static void direct_grant(uint32_t generation)
{
  uint8_t i;
  uint8_t b[11];
  memset(b, 0, sizeof b);
  b[0] = 0xF2;                         // Doom late-handoff grant
  b[1] = S_IDLE;
  memcpy(b + 7, &generation, 4);
  // Exactly as in Doom: F2 remains selected until the one port write which
  // both terminates the command and releases the FPGA SPI drivers.
  IRQ_OFF();
  SPI_CTRL = CS_ON;
  SPI_DATA = C_WR_REGS;
  SPI_DATA = R_COMMAND;
  (void)SPI_DATA;
  for (i = 0; i != sizeof b; ++i) SPI_DATA = b[i];
  spi_guard = SPI_GRANTED;
  SPI_CTRL = 0x82;                    // atomically release Z-controller SPI
  IRQ_ON();
}

static void no_grant(int32_t rc)
{
  (void)rc;                        // not kept in result: fifo_local() reads any nonzero one as a failed handoff
  --handoff_diag.calls;
  handoff_diag.result = 0;
  handoff_diag.phase = 4;
}

static uint8_t handoff_timeout(void)
{
  /* Do NOT claim #02, delete the object, reset FT or start another ESP
   * command. The abandoned ELF may still own the bus (or the command slot).
   * Before a grant we can safely release too: ESP cannot acquire without F2. */
  spi_guard = SPI_FROZEN;
  SPI_CTRL = 0x82;
  asset_ok = 0;
  last_status = 0xF0;
  ++handoff_diag.failures;
  handoff_diag.elapsed = ticks - handoff_diag.started;
  video_handoff();               // UART only; no FT / ESP reads
  return ZF_TIMEOUT;
}

uint8_t zf_asset_init(void) BANKED
{
  uint8_t h, r, pg = PG_ASSET_ELF;
  uint32_t size, off;
  uint16_t at, n;
  guard(); asset_ok = 0;
  if (!fw_new) return ZF_ERROR;    // the covers stay on the Z80 path (CMD_LOADIMAGE)
  PAGE3(pg); size = *(uint32_t *)WIN3;
  if (!size || size > 0x10000UL) return ZF_ERROR;
  if ((r = make_obj(size, OBJ_ELF, &h))) return r;
  for (off = 0; off < size; off += n) {
    at = off ? 0 : 4;
    PAGE3(PG_ASSET_ELF + (uint8_t)((off + 4) >> 14));
    n = PIECE - at;
    if (n > size - off) n = (uint16_t)(size - off);
    if ((r = write_obj(h, off, WIN3 + at, n))) { zf_delete_obj(h); return r; }
  }
  wr(R_HANDLE, &h, 1);
  if ((r = run(CMD_LOAD_ELF, 50 * 5))) { zf_delete_obj(h); return r; }
  asset_lib = rd8(R_LIB);
  asset_ok = 1;
  return ZF_OK;
}

uint8_t zf_asset_ready(void) BANKED { return asset_ok; }

uint8_t zf_asset_cover(uint8_t jpeg_handle, uint32_t jpeg_size) BANKED
{
  uint8_t b[14], s;
  uint16_t t0;
  uint32_t generation;
  int32_t rc;
  uint32_t budget;
  if (spi_guard) return ZF_TIMEOUT;
  if (!asset_ok || jpeg_size > 0x7fffffffUL) return ZF_ERROR;
  guard();
  ++handoff_diag.calls;
  handoff_diag.started = ticks;
  handoff_diag.generation = 0;
  handoff_diag.result = -1;
  handoff_diag.phase = 1;
  memset(b, 0, sizeof b); b[0] = 1; memcpy(b + 1, &jpeg_size, 4);
  b[10] = b[11] = b[12] = jpeg_handle; b[13] = asset_lib;
  wr(R_FUNC, b, sizeof b);
  // Start the ELF while ZX still owns the FPGA bus.  The ELF reaches the
  // same acquire barrier used by Doom and publishes status 06 plus a fresh
  // generation.  Only then may ZX grant the physical bus with F2/#82.
  cmd(CMD_RUN_FUNC3_API);
  t0 = ticks;
  budget = 0x200000UL;
  do {
    s = rd8(R_STATUS);
    /* An error or READY before status 6: the ESP never asked for the bus (a rejected or cut JPEG,
     * not 480x480, the ELF gone after an ESP restart). The bus never left the Z80, so the call is
     * not an open handoff: fifo_local() (video.c) must still allow the FIFO recovery, else the
     * next FIFO fault or F5 released the bus for good (SPI_FROZEN). */
    if (s & 0x80) { no_grant(s); video_handoff(); return result(s); }
    /* A rejected / malformed JPEG returns without ever asking for SPI.
     * READY is final too; do not wait ten seconds for a nonexistent grant. */
    if (s == S_READY) {
      no_grant((int32_t)rd32(R_RETVAL));
      handoff_diag.elapsed = ticks - handoff_diag.started;
      video_handoff();
      return ZF_ERROR;
    }
    if ((uint16_t)(ticks - t0) > 50 * 10 || !--budget) return handoff_timeout();
  } while (s != 6);
  generation = rd32(0x28);
  handoff_diag.generation = generation;
  handoff_diag.phase = 2;
  ++handoff_diag.grants;
  direct_grant(generation);
  t0 = ticks;
  budget = 0x200000UL;
  while (!(SPI_CTRL & 0x80)) {
    if ((uint16_t)(ticks - t0) > 50 * 10 || !--budget) return handoff_timeout();
  }
  // The completion latch fires only after FT is back in single mode and ESP
  // is a slave. Give the 1-us pulse time to finish before reclaiming the bus.
  { volatile uint16_t settle; for (settle = 0; settle < 2000; ++settle) {} }
  SPI_CTRL = 0x02;
  spi_guard = SPI_ZX;
  ++handoff_diag.acks;
  handoff_diag.phase = 3;
  s = wait(50 * 2, 0xFF);
  if (s == 0xF0) return handoff_timeout();
  if (s != S_READY) return result(s);
  rc = (int32_t)rd32(R_RETVAL);
  handoff_diag.result = rc;
  handoff_diag.phase = 4;
  handoff_diag.elapsed = ticks - handoff_diag.started;
  video_handoff();
  return rc == 0 ? ZF_OK : ZF_ERROR;
}
#endif

#ifdef TEST_JSON
uint8_t zf_asset_test_pages(uint8_t page, uint32_t size) BANKED
{
  uint8_t h, r;
  uint32_t off;
  uint16_t at, n;
  if (!asset_ok || !size || size > 0x10000UL) return ZF_ERROR;
  if ((r = make_obj(size, 1, &h))) return r;
  for (off = 0; off < size; off += n) {
    at = off ? 0 : 4;
    PAGE3(page + (uint8_t)((off + 4) >> 14));
    n = PIECE - at;
    if (n > size - off) n = (uint16_t)(size - off);
    if ((r = write_obj(h, off, WIN3 + at, n))) break;
  }
  if (!r) r = zf_asset_cover(h, size);
  zf_delete_obj(h);
  return r;
}
#endif

// a status that is neither IDLE nor BUSY (nor `also`), or W_TIMEOUT after `timeout` frames
#define W_TIMEOUT 0xF0
static uint8_t wait(uint16_t timeout, uint8_t also)
{
  uint16_t t0 = ticks, last_tick = t0, now, budget = 0xFFFF;
  uint8_t s;
  for (;;) {
    s = rd8(R_STATUS);
    if (s != S_IDLE && s != S_BUSY && s != also) return s;
    ft_busy();                         // the spinner turns while the ESP works
    now = ticks;
    if (now != last_tick) { last_tick = now; budget = 0xFFFF; }
    else if (!--budget) return W_TIMEOUT; // also bounded if frame IRQ stops
    if ((uint16_t)(now - t0) > timeout) return W_TIMEOUT;
  }
}

static uint8_t result(uint8_t s)
{
  last_status = s;
  if (s == S_READY) return ZF_OK;
  if (s == W_TIMEOUT) return ZF_TIMEOUT;
  return ZF_ERROR;
}

static uint8_t run(uint8_t c, uint16_t timeout)
{
  cmd(c);
  return result(wait(timeout, 0xFF));
}

uint8_t zf_last_status(void) BANKED { return last_status; }

// ---- Legacy HTTP_GET fallback. While a GET runs the firmware runs another command too (its
// set_status(BUSY) frees the gate) and that one's STATUS hides the GET's; BREAK does not stop a GET,
// and the GET answers in R_HANDLE / R_SIZE: so
// one GET at a time, and every other call first waits for it (guard) and keeps its answer for
// zf_get_poll. Async HTTP v1 instead has private worker state and leaves this channel free.
static uint8_t g_busy;             // a GET runs
static uint8_t g_done, g_s, g_h;   // its answer, not yet taken by zf_get_poll
static uint32_t g_size;
static uint16_t g_t0;
#define G_TIMEOUT (50 * 120)

static void collect(uint8_t s)
{
  g_busy = 0;
  g_done = 1;
  g_s = s;
  if (s == S_READY) { g_h = rd8(R_HANDLE); g_size = rd32(R_SIZE); }
}

static void guard(void)
{
  uint16_t t;
  if (spi_guard) return;
  if (http_async) return;           // HTTP worker never owns the command registers
  if (!g_busy) return;
  t = ticks - g_t0;
  collect(wait(t < G_TIMEOUT ? G_TIMEOUT - t : 0, 0xFF));
}

uint8_t zf_busy(void) BANKED { return g_busy && !http_async; }
uint8_t zf_vis_sideband(void) BANKED { return fw_new; }

uint8_t zf_detect(zf_info_t *info) BANKED
{
  uint8_t s, b[6];
  guard();
  memset(info, 0, sizeof(*info));
  s = rd8(R_STATUS);
  if (s == 0xFF) return 0;               // nothing drives MISO: no module (Go, Mini)
  if (s == S_BUSY) {                     // a command left running, or still starting
    if (wait(50, 0xFF) >= W_TIMEOUT) return 0;
  }
  if (run(CMD_GET_VER, 50)) return 0;
  rd(R_STR, b, 6);
  info->api = b[0];
  info->feat = b[1] | (uint16_t)b[2] << 8;
  info->ver[0] = b[3]; info->ver[1] = b[4]; info->ver[2] = b[5];
  b[0] = 2;                              // the build string
  wr(R_STR, b, 1);
  if (!run(CMD_GET_INFO_STR, 50)) {
    uint8_t n = rd8(R_STR);
    if (n > sizeof(info->build) - 1) n = sizeof(info->build) - 1;
    rd(R_STRDATA, (uint8_t *)info->build, n);
    info->build[n] = 0;
  }
  // last: its DATA_SIZE (0x03..0x06) is where GET_VER and GET_INFO_STR answered
  fw_new = !run(CMD_VFS_STATE, 50);
  http_async = !run(CMD_HTTP_ASYNC_INFO, 50) && rd8(R_STR) == 1;
  return 1;
}

uint8_t zf_netstate(void) BANKED
{
  guard();
  if (run(CMD_NETSTATE, 50)) return 0xFF;
  return rd8(R_STR);
}

uint8_t zf_own_ip(char *ip) BANKED
{
  uint8_t b[4], i;
  char *p = ip;
  guard();
  ip[0] = 0;
  if (run(CMD_GET_IP, 50)) return ZF_ERROR;
  rd(R_OWN_IP, b, 4);
  if (!(b[0] | b[1] | b[2] | b[3])) return ZF_OK;
  for (i = 0; i < 4; i++) {
    uint8_t v = b[i];
    if (v >= 100) *p++ = '0' + v / 100;
    if (v >= 10) *p++ = '0' + v / 10 % 10;
    *p++ = '0' + v % 10;
    *p++ = i < 3 ? '.' : 0;
  }
  return ZF_OK;
}

static uint8_t set_str(uint8_t c, const char *s)
{
  uint8_t b[62], n = (uint8_t)strlen(s);
  if (n > 61) n = 61;
  b[0] = n;
  memcpy(b + 1, s, n);
  wr(R_STR, b, n + 1);
  return run(c, 50);
}

uint8_t zf_join(const char *ssid, const char *pass) BANKED
{
  uint8_t r;
  guard();
  if ((r = set_str(CMD_AP_NAME, ssid))) return r;
  if ((r = set_str(CMD_AP_PWD, pass))) return r;
  if ((r = run(CMD_AP_CONNECT, 50 * 30))) return r;
  return zf_netstate() == 2 ? ZF_OK : ZF_ERROR;
}

// SET_URL: the URL as a host DMA write; the ESP32-S3 slave DMA takes whole 32-bit words, so the
// bytes are padded with zeros to a multiple of 4 (DATA_SIZE is the length itself)
static uint8_t set_url(const char *url)
{
  uint16_t n = (uint16_t)strlen(url);
  uint8_t s, pad;
  if (n > 1023) return ZF_ERROR;
  wr32(R_SIZE, n);
  cmd(CMD_SET_URL);
  s = wait(50 * 2, 0xFF);
  if (s != S_M2S) return result(s);
  SPI_CTRL = CS_ON;
  SPI_DATA = C_WR_DATA;
  (void)SPI_DATA;
  (void)SPI_DATA;
  spi_out((const uint8_t *)url, n);
  for (pad = (uint8_t)(-n & 3); pad; pad--) SPI_DATA = 0;
  SPI_CTRL = CS_OFF;
  end_xfer(C_W_END);
  return result(wait(50 * 2, S_M2S));
}

uint8_t zf_http_get(const char *url, uint8_t *handle, uint32_t *size) BANKED
{
  uint8_t s;
  guard();
  if ((s = set_url(url))) return s;
  if ((s = run(CMD_HTTP_GET, 50 * 45))) return s;   // the firmware times out after 30 s of silence
  *handle = rd8(R_HANDLE);
  *size = rd32(R_SIZE);
  return ZF_OK;
}

// the GET of url started; ZF_OK, else the error of SET_URL
uint8_t zf_get_start(const char *url) BANKED
{
  uint8_t s;
  if (http_async && g_busy) return ZF_BUSY;
  guard();
  if ((s = set_url(url))) return s;
  if (http_async) {
    if ((s = run(CMD_HTTP_ASYNC_START, 50))) return s;
  } else cmd(CMD_HTTP_GET);
  g_busy = 1;
  g_done = 0;
  g_t0 = ticks;
  return ZF_OK;
}

// ZF_BUSY while the GET runs, else its result (handle, size when ZF_OK)
uint8_t zf_get_poll(uint8_t *handle, uint32_t *size) BANKED
{
  uint8_t s;
  if (http_async && g_busy) {
    if ((s = run(CMD_HTTP_ASYNC_POLL, 50))) {
      run(CMD_HTTP_ASYNC_CANCEL, 50);   // the worker may go on: free it for the next START
      g_busy = 0;
      return s;
    }
    s = rd8(R_STR);
    if (s == 1) {
      if ((uint16_t)(ticks - g_t0) <= G_TIMEOUT) return ZF_BUSY;
      run(CMD_HTTP_ASYNC_CANCEL, 50);
      g_busy = 0;
      return result(W_TIMEOUT);
    }
    g_busy = 0;
    if (s != 2) {
      s = s == 3 ? rd8(R_HTTP_ERR) : 0x81;
      return result(s == S_READY ? 0x81 : s);   // never ZF_OK without a handle
    }
    *handle = rd8(R_HANDLE);
    *size = rd32(R_SIZE);
    return ZF_OK;
  }
  if (g_busy && !http_async) {
    s = rd8(R_STATUS);
    if (s == S_IDLE || s == S_BUSY) {
      if ((uint16_t)(ticks - g_t0) <= G_TIMEOUT) return ZF_BUSY;
      s = W_TIMEOUT;
    }
    collect(s);
  }
  if (!g_done) return ZF_ERROR;
  g_done = 0;
  *handle = g_h;
  *size = g_size;
  return result(g_s);
}

uint8_t zf_audio_url(const char *url) BANKED
{
  uint8_t s, fmt = 0;                // the format from the Content-Type
  guard();
  if ((s = set_url(url))) return s;
  wr(R_AUDIO_FORMAT, &fmt, 1);
  return run(CMD_AUDIO_URL, 50 * 2);
}

uint8_t zf_audio_url_file(const char *url) BANKED
{
  uint8_t s, fmt = 0;                // the format from the Content-Type
  guard();
  if ((s = set_url(url))) return s;
  wr(R_AUDIO_FORMAT, &fmt, 1);
  wr32(R_OFFSET, 0);
  return run(CMD_AUDIO_URL_FILE, 50 * 2);
}

uint8_t zf_audio_seek(uint32_t offset) BANKED
{
  guard();
  wr32(R_OFFSET, offset);
  return run(CMD_AUDIO_FLUSH, 50 * 2);
}

uint8_t zf_audio_state(zf_audio_t *a) BANKED
{
  uint8_t s;
  guard();
  if ((s = run(CMD_AUDIO_STATE, 50))) return s;
  rd(R_AUDIO_STATE, (uint8_t *)a, sizeof(zf_audio_t));
  return ZF_OK;
}

uint8_t zf_audio_vis(uint8_t *lv) BANKED
{
  uint8_t c = CMD_AUDIO_VIS, s;
  if (g_busy && !http_async) {
    // an older firmware would run it and its STATUS would take the place of the GET's
    if (!fw_new) return ZF_BUSY;
    // the GET has ended (STATUS left BUSY): the firmware would run 0x9B as a command and its READY
    // would hide an error of the GET; zf_get_poll takes that STATUS first. A GET that ends between
    // this read and the write below still can (a few microseconds).
    if (rd8(R_STATUS) != S_BUSY) return ZF_BUSY;
    // Sideband AUDIO_GET_VIS: write only COMMAND.  Writing STATUS=IDLE here
    // would hide the HTTP command's BUSY state and corrupt its completion.
    // The ESP command ISR has committed the snapshot when this SPI write
    // returns; no READY handshake is used for this sideband form.
    wr(R_COMMAND, &c, 1);
  } else {
    guard();
    if ((s = run(CMD_AUDIO_VIS, 50))) return s;
  }
  rd(R_AUDIO_STATE, lv, 20);
  return ZF_OK;
}

static uint8_t audio_param(uint8_t c, uint8_t v)
{
  guard();
  wr(R_AUDIO_FORMAT, &v, 1);           // ESP_REG_AUDIO_PARAM: the same register
  return run(c, 50 * 2);
}

uint8_t zf_audio_pause(uint8_t on) BANKED { return audio_param(CMD_AUDIO_PAUSE, on); }
uint8_t zf_audio_volume(uint8_t att) BANKED { return audio_param(CMD_AUDIO_VOLUME, att); }

void zf_audio_stop(void) BANKED
{
  guard();
  run(CMD_AUDIO_STOP, 50 * 2);
}

uint8_t zf_read_obj(uint8_t handle, uint32_t off, uint8_t *dst, uint16_t n) BANKED
{
  uint8_t s;
  guard();
  wr(R_HANDLE, &handle, 1);
  wr32(R_OFFSET, off);
  wr32(R_SIZE, n);
  cmd(CMD_READ_OBJECT);
  s = wait(50 * 2, 0xFF);
  if (s != S_S2M) return result(s);
  SPI_CTRL = CS_ON;
  SPI_DATA = C_RD_DATA;
  (void)SPI_DATA;
  (void)SPI_DATA;
  (void)SPI_DATA;
  spi_in(dst, n);
  SPI_CTRL = CS_OFF;
  end_xfer(C_R_END);
  return result(wait(50, S_S2M));
}

void zf_delete_obj(uint8_t handle) BANKED
{
  guard();
  wr(R_HANDLE, &handle, 1);
  run(CMD_DELETE_OBJ, 50 * 2);
}
