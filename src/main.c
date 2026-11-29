// Ф2: the ESP client and the JSON of Audius, on a plain debug screen (the real UI is Ф3):
// the ESP and the Wi-Fi, the trending list fetched and parsed (bytes, tracks, time), the list with a
// cursor, Enter = the 150x150 cover of the track at the cursor, R = fetch again.
#include <string.h>
#include "ts.h"
#include "ft.h"
#include "kbd.h"
#include "fmt.h"
#include "zifi32.h"
#include "net.h"
#include "config.h"

#define COVER_ADDR 0UL           // the decoded cover in RAM_G (RGB565, 150x150)
#define ROWS       16
#define ROW_H      28

static zf_info_t esp;
static uint8_t esp_ok, net_state, cover_state;   // cover: 0 none, 1 shown, else the error
static char ip[16];
static char status[96];
static char line[128];
static uint16_t cursor, top, cover_of;
static uint32_t fetch_frames;
static const char url_trending[] = API_BASE "/tracks/trending?limit=20&" APP_NAME_Q;

static uint32_t ft_frames(void) { return ft_rd32(FT_REG_FRAMES); }

static void head(const char *msg)
{
  uint16_t w = ft_w;
  ft_c(CMD_DLSTART);
  ft_c(DL_CLEAR_COLOR_RGB(16, 16, 28));
  ft_c(DL_CLEAR(1, 1, 1));
  ft_c(DL_VERTEX_FORMAT(0));
  ft_c(DL_COLOR_RGB(255, 85, 0));
  ft_text(20, 12, 29, 0, "karabas-audius");
  ft_c(DL_COLOR_RGB(150, 160, 180));
  ft_text(w - 20, 18, 26, OPT_RIGHTX, APP_VERSION " - ESP + JSON test");
  ft_c(DL_COLOR_RGB(220, 220, 230));
  ft_text(20, 50, 26, 0, status);
  if (msg) ft_text(20, 72, 26, 0, msg);
}

static void show_msg(const char *msg)
{
  head(msg);
  ft_c(DL_DISPLAY());
  ft_c(CMD_SWAP);
  ft_flush();
}

static void make_status(void)
{
  char *p = status;
  if (!esp_ok) { fmt_str(p, "ZiFi32: not found"); return; }
  p = fmt_str(p, "ZiFi32 ");
  p = fmt_u32(p, esp.ver[0]); *p++ = '.';
  p = fmt_u32(p, esp.ver[1]); *p++ = '.';
  p = fmt_u32(p, esp.ver[2]);
  p = fmt_str(p, " api ");
  p = fmt_u32(p, esp.api);
  p = fmt_str(p, " feat ");
  p = fmt_u32(p, esp.feat);
  p = fmt_str(p, "  |  Wi-Fi: ");
  if (net_state == 2) {
    if (wcfg.ssid[0]) { p = fmt_ascii(p, wcfg.ssid, 24); p = fmt_str(p, " "); }
    p = fmt_str(p, ip[0] ? (const char *)ip : "up");
  } else if (!wcfg.card) p = fmt_str(p, "no /zifi/gopher.ini on SD1 / SD2");
  else if (!wcfg.autoconn) p = fmt_str(p, "autoconnect = 0 in gopher.ini");
  else {
    p = fmt_str(p, "cannot join ");
    p = fmt_ascii(p, wcfg.ssid, 24);
    p = fmt_str(p, " (#");
    p = fmt_hex16(p, zf_last_status());
    p = fmt_str(p, ")");
  }
}

// the ESP keeps no network across a reset: join the one of the settings unless it is up
static void connect(void)
{
  char *p;
  net_state = zf_netstate();
  if (net_state != 2) {
    fmt_str(status, "Reading the Wi-Fi settings...");
    show_msg(0);
    if (wifi_cfg_read() && wcfg.autoconn) {
      p = fmt_str(status, "Joining ");
      p = fmt_ascii(p, wcfg.ssid, 32);
      fmt_str(p, wcfg.card == 1 ? " (SD1)..." : " (SD2)...");
      show_msg(0);
      zf_join(wcfg.ssid, wcfg.pass);
      net_state = zf_netstate();
    }
  }
  ip[0] = 0;
  if (net_state == 2) zf_own_ip(ip);
  make_status();
}


static void load_list(void)
{
  uint32_t f0;
  show_msg("Loading trending...");
  f0 = ft_frames();
  net_fetch(url_trending);
  fetch_frames = ft_frames() - f0;
  cursor = top = 0;
  cover_state = 0;
}

static void list_line(char *p)
{
  if (fetch.err) {
    p = fmt_str(p, "Error: step ");
    p = fmt_u32(p, fetch.step);
    p = fmt_str(p, " err ");
    p = fmt_u32(p, fetch.err);
    p = fmt_str(p, " status #");
    fmt_hex16(p, fetch.status);
    return;
  }
  p = fmt_u32(p, track_count);
  p = fmt_str(p, " tracks, ");
  p = fmt_u32(p, fetch.bytes);
  p = fmt_str(p, " bytes, ");
  p = fmt_u32(p, fetch_frames * 50 / 3);     // FT812 frames at 60 Hz -> ms
  fmt_str(p, " ms");
}

static void frame(void)
{
  uint16_t w = ft_w, i, y;
  track_t *t;
  char *p;
  list_line(line);
  head(line);
  for (i = 0; i < ROWS && top + i < track_count; i++) {
    y = 110 + i * ROW_H;
    if (top + i == cursor) {
      ft_c(DL_COLOR_RGB(60, 40, 90));
      ft_c(DL_BEGIN(FT_RECTS));
      ft_c(DL_VERTEX2F(14, y - 2));
      ft_c(DL_VERTEX2F(w - 200, y + ROW_H - 4));
      ft_c(DL_END());
    }
    t = track_at(top + i);
    p = fmt_mss(line, t->duration);
    p = fmt_str(p, "  ");
    p = fmt_ascii(p, t->artist, 20);
    p = fmt_str(p, " - ");
    fmt_ascii(p, t->title, 40);
    ft_c(DL_COLOR_RGB(235, 235, 240));
    ft_text(20, y, 27, 0, line);
  }
  if (cover_state == 1) {
    ft_c(DL_COLOR_RGB(255, 255, 255));
    ft_c(DL_BITMAP_SOURCE(COVER_ADDR));
    ft_c(DL_BITMAP_LAYOUT(FT_RGB565, 150 * 2, 150));
    ft_c(DL_BITMAP_SIZE(0, 0, 0, 150, 150));
    ft_c(DL_BEGIN(FT_BITMAPS));
    ft_c(DL_VERTEX2F(w - 170, 110));
    ft_c(DL_END());
  } else if (cover_state) {
    p = fmt_str(line, "cover err #");
    fmt_hex16(p, cover_state);
    ft_c(DL_COLOR_RGB(255, 120, 120));
    ft_text(w - 170, 110, 26, 0, line);
  }
  if (track_count) {
    t = track_at(cursor);
    p = fmt_str(line, "id ");
    p = fmt_str(p, t->id);
    p = fmt_str(p, "  plays ");
    fmt_u32(p, t->plays);
    ft_c(DL_COLOR_RGB(150, 160, 180));
    ft_text(w - 170, 270, 26, 0, line);
  }
  ft_c(DL_COLOR_RGB(150, 160, 180));
  ft_text(20, ft_h - 30, 26, 0, "Up / Down, PgUp / PgDn: move   Enter: cover   R: reload");
  ft_c(DL_DISPLAY());
  ft_c(CMD_SWAP);
  ft_flush();
}

static void move(int16_t d)
{
  int16_t c = (int16_t)cursor + d;
  if (!track_count) return;
  if (c < 0) c = 0;
  if (c >= (int16_t)track_count) c = track_count - 1;
  cursor = c;
  if (cursor < top) top = cursor;
  if (cursor >= top + ROWS) top = cursor - ROWS + 1;
}

void main(void)
{
  uint16_t k;
  uint32_t seen;
  TS_BORDER = 0;
  kbd_init();
  if (!ft_init(FT_800X600_60)) {
    TS_BORDER = 2;               // no FT812: red border, stay on the Spectrum screen
    for (;;) __asm__("halt");
  }
  TS_VCONFIG = VID_FT;
  __asm__("ei");
  fmt_str(status, "Looking for the ZiFi32...");
  show_msg(0);
#ifdef TEST_JSON
  esp_ok = 1;                    // make emujson: the JSON is in the SPG
  net_state = 2;
  wifi_cfg_read();               // the settings of the SD image (its SSID shown, no join)
  fmt_str(ip, wcfg.card == 1 ? "TEST cfg SD1" : wcfg.card == 2 ? "TEST cfg SD2" : "TEST no cfg");
  make_status();
#else
  esp_ok = zf_detect(&esp);
  if (esp_ok) connect();
  else make_status();
#endif
  if (esp_ok && net_state == 2) load_list();
  seen = ft_frames();
  for (;;) {
    while ((k = kbd_get()) != K_NONE) {
      switch (K_CODE(k)) {
      case K_UP: move(-1); break;
      case K_DOWN: move(1); break;
      case K_PGUP: move(-ROWS); break;
      case K_PGDN: move(ROWS); break;
      case K_ENTER:
        if (track_count) {
          show_msg("Loading the cover...");
          cover_state = net_cover(cursor, COVER_ADDR);
          if (!cover_state) cover_state = 1;
          cover_of = cursor;
        }
        break;
      case 'r': case 'R':
        if (esp_ok) {
          connect();
          if (net_state == 2) load_list();
        }
        break;
      }
    }
    if (cover_state == 1 && cover_of != cursor) cover_state = 0;
    if (ft_idle()) frame();
    while (ft_frames() == seen) __asm__("halt");
    seen = ft_frames();
  }
}
