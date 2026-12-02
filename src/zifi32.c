#include <string.h>
#include "ts.h"
#include "ft.h"
#include "zifi32.h"

#define CS_ON   0x13           // bit 4: ESP; bit 0 stays 1 (0 hands the bus to the ESP), bit 1: SD off
#define CS_OFF  0x03

#define C_WR_REGS 0x01
#define C_RD_REGS 0x02
#define C_WR_DATA 0x03
#define C_RD_DATA 0x04
#define C_W_END   0x07
#define C_R_END   0x08

#define R_COMMAND 0x00
#define R_STATUS  0x01
#define R_STR     0x02         // STRING_TYPE / STRING_SIZE, API, NETSTATE
#define R_STRDATA 0x03         // STRING_DATA, FEAT
#define R_SIZE    0x03         // DATA_SIZE (4)
#define R_OFFSET  0x07         // DATA_OFFSET (4)
#define R_HANDLE  0x0B
#define R_OWN_IP  0x30

#define S_IDLE    0x00
#define S_READY   0x01
#define S_BUSY    0x02
#define S_M2S     0x03
#define S_S2M     0x04

#define CMD_GET_INFO_STR 0x01
#define CMD_GET_VER      0x02
#define CMD_NETSTATE     0x11
#define CMD_AP_NAME      0x13
#define CMD_AP_PWD       0x14
#define CMD_AP_CONNECT   0x16
#define CMD_SET_URL      0x18
#define CMD_GET_IP       0x19
#define CMD_HTTP_GET     0x20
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

static uint8_t last_status;

static uint8_t rd8(uint8_t reg)
{
  uint8_t v;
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
  SPI_CTRL = CS_ON;
  SPI_DATA = c;
  (void)SPI_DATA;
  SPI_CTRL = CS_OFF;
}

// a status that is neither IDLE nor BUSY (nor `also`), or W_TIMEOUT after `timeout` frames
#define W_TIMEOUT 0xF0
static uint8_t wait(uint16_t timeout, uint8_t also)
{
  uint16_t t0 = ticks;
  uint8_t s;
  for (;;) {
    s = rd8(R_STATUS);
    if (s != S_IDLE && s != S_BUSY && s != also) return s;
    ft_busy();                         // the spinner turns while the ESP works
    if ((uint16_t)(ticks - t0) > timeout) return W_TIMEOUT;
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

// ---- HTTP_GET in the background. While a command runs the firmware drops every other one (only
// BREAK is looked at, and it does not stop a GET), and the GET answers in R_HANDLE / R_SIZE: so
// one GET at a time, and every other call first waits for it (guard) and keeps its answer for
// zf_get_poll. The channel is free only when STATUS has left BUSY, whatever the Z80 gave up.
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
  if (!g_busy) return;
  t = ticks - g_t0;
  collect(wait(t < G_TIMEOUT ? G_TIMEOUT - t : 0, 0xFF));
}

uint8_t zf_busy(void) BANKED { return g_busy; }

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
  guard();
  if ((s = set_url(url))) return s;
  cmd(CMD_HTTP_GET);
  g_busy = 1;
  g_done = 0;
  g_t0 = ticks;
  return ZF_OK;
}

// ZF_BUSY while the GET runs, else its result (handle, size when ZF_OK)
uint8_t zf_get_poll(uint8_t *handle, uint32_t *size) BANKED
{
  uint8_t s;
  if (g_busy) {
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
  uint8_t s;
  guard();
  if ((s = run(CMD_AUDIO_VIS, 50))) return s;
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
