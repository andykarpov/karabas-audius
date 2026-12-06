// The screens (bank BANK_UI), 640x480 on the FT812. The strings are UTF-8 here and become the code
// page of the fonts at the build (tools/cpsrc.py); the track data are UTF-8 and are turned into it
// by cp_from_utf8.
//   Browse: the header with the tabs, the view: a title row (the period of the trending, the search
//   field, the genre, the artist) and 7 rows (cover, title, artist, time), or the genres to pick;
//   the panel of the row at the cursor (its cover once the track was played), the player bar.
//   Playing: the 480x480 cover at half size, title, artist, progress, the controls, what is next.
// The views are the lists of net.h (L_TREND, L_SEARCH, L_GENRE, L_ARTIST: 128 tracks each, kept
// while another is shown) and the genre picker. The player keeps the record of its track (prec), so
// it plays on through the list it came from while another is shown.
// Keys: F1 / F2 / F3 the tabs, Up / Down / PgUp / PgDn (the next 20 tracks come at the end of a
// list), Enter = play, Tab = the other screen, Space = pause, S = stop, R = load again, T = the
// period, A = the tracks of the artist, Esc = back; in the search field the letters type (Ins =
// Russian / Latin). The player: Left / Right = 10 s back / on, Shift + Left / Right = a minute,
// F5: diagnostic video rebuild without stopping ESP audio (RGB test frame, then UI).
// Home = the start, Ctrl + Left / Right = the track before / after (a seek needs the ESP firmware
// with AUDIO_URL_FILE; an older one plays by AUDIO_URL, the seek controls are grey).
// make emujson (TEST_JSON): 1 loading, 2 no Wi-Fi settings, 3 network error, 4 no cover, 0 back,
// P = a fake playing state.
#include <string.h>
#include "ts.h"
#include "ft.h"
#include "kbd.h"
#include "fmt.h"
#include "zifi32.h"
#include "net.h"
#include "config.h"
#include "font.h"
#include "cp.h"
#include "vis.h"
#include "seek.h"
#include "ui.h"
#include "video.h"
#include "dlcache.h"
#ifdef FULL_FT_TEST
volatile uint8_t full_ft_stage, full_ft_result;
volatile uint8_t full_ft_injected, full_ft_recovered;
#endif

// RAM_G: one cover, the 480x480 of the track played (Enter, or the next one of its list): the
// playing screen at half size, the panel at 150. The rows have none and nothing is fetched while
// the list is browsed: a cover took seconds and the keys waited.
#define BIG_ADDR   0x00000UL      // 480x480 RGB565 (460800 bytes)
#define FONT_ADDR  0x90000UL      // the fonts (res/font*.bin, about 300 KB)
#define FONT14_ADDR 0x70800UL     // res/font14.bin (40 KB) after the cover
#define PG_FONT16  0x80           // their SPG pages (Makefile)
#define PG_FONT20  0x84
#define PG_FONT28  0x89
#define PG_FONT14  0xA1

#define W 640
#define H 480
#define ROWS   9                  // the rows of a list under its title row
#define TITLE_Y 52
#define ROW_Y  88
#define ROW_H  38
#define LIST_W 404
#define PANEL_X 414
#define BAR_Y  432

// the palette: dark blue-violet, the orange of karabas
#define C_TOP    0x12141FUL
#define C_BOTTOM 0x1E1530UL
#define C_PANEL  0x1A1C2CUL
#define C_SEL    0x2D2547UL
#define C_ACCENT 0xFF5A1FUL
#define C_TEXT   0xF2F2F5UL
#define C_DIM    0x8C90A6UL
#define C_BAR    0x0B0C14UL
#define C_TRACK  0x34364AUL
#define C_OK     0x3CCB7FUL
#define C_BAD    0xE5484DUL

enum { SCR_BROWSE, SCR_PLAYING };
enum { ST_OK, ST_LOADING, ST_NOWIFI, ST_ERROR, ST_NOESP, ST_JOINING, ST_NOJOIN };
// ST_NOWIFI: no network settings; ST_NOJOIN: the network of the settings did not give an address

enum { TAB_TREND, TAB_SEARCH, TAB_GENRE };
#define V_GENRES 0xFE                 // view: the genre picker (else a list L_*)

static uint8_t screen, state, err_code;
static uint8_t tab, view = L_TREND, back_view;   // back_view: where Esc goes from the artist
static uint16_t cur_of[LISTS], top_of[LISTS];   // the cursor and the first row of each list
static uint16_t off_of[LISTS];        // the offset of the next page of a list
static uint8_t more_of[LISTS];        // 1: a page came full, the next one may have more
static uint8_t err_of[LISTS];         // the ESP status of a list that failed, 0 ok
static uint8_t loaded_of[LISTS];      // 1: the list was fetched
#define cursor cur_of[list_cur]
#define top    top_of[list_cur]
static uint8_t gcur, gtop, genre_i;   // the genre picker, the genre chosen
static uint8_t period;                // the period of the trending: week, month, all time
static char query[33];                // the search, in the code page
static uint8_t qlen, sfocus = 1;      // sfocus: the keys go to the search field
static char artist[48], artist_id[16];   // the artist of L_ARTIST
static uint8_t more_now;              // the next page is being fetched (the bar says so)
static uint16_t big_of = 0xFFFF;      // the record whose 480x480 cover is in RAM_G
static uint16_t prec = 0xFFFF;        // the record of the track of the player, 0xFFFF none
#define SOLO_REC LIST_REC(LISTS, 0)   // the record of a playing track whose list was fetched again
#define IN_LIST(r) ((r) / TRACKS_MAX < LISTS)
static uint8_t big_ok, paused;
enum { P_IDLE, P_CONNECT, P_PLAY, P_FAIL, P_RESOLVE };   // P_RESOLVE: the stream URL is being fetched
static uint8_t pstate, psrc, pfail;   // the player: state, the source tried, why it failed
static uint32_t pt0;                  // frames when the source was started
static uint8_t pfile;                 // the track plays by AUDIO_URL_FILE (it can seek, it ends)
static uint8_t no_file_cmd;           // the ESP answered AUDIO_URL_FILE with "no such command"
static uint16_t pbase;                // seconds of the last seek (PLAYED counts from it)
static uint16_t seek_to;              // the time the seek keys chose
static uint8_t seek_wait;             // frames until it is sent (the keys gather meanwhile)
static uint8_t seeking, seek_tries;   // sent, the sound is not there yet; tries of a refused one
#define SEEK_DELAY 20
static uint8_t switch_wait;           // frames until the track of Ctrl+arrows is fetched (the keys gather)
#define SWITCH_DELAY 36               // 0.6 s
// the network jobs (net_sched): the stream of which record stream (audius.h) holds and since when
static uint16_t stream_rec = 0xFFFF;
static char stream_id[16];
static uint32_t stream_f;
#define STREAM_AGE (60UL * 60 * 25)   // frames a fetched stream URL (signed) is used for: 25 min (still 206 after 30)
static uint8_t want;                  // ESP commands that waited for a GET (the ESP drops them meanwhile)
#define W_STOP  1
#define W_PAUSE 2
#define W_VOL   4
static uint32_t play_f, au_f;         // frames() when the sound came, at the last player poll
static uint8_t pre_stage;             // what is fetched ahead for the next track: 0 stream, 1 cover, 2 done
static uint8_t src_ahead;             // the sources tried were fetched ahead: none plays = fetch them again once
static uint16_t pdur;                 // the duration of the track played
#define PRE_AFTER (60UL * 10)         // frames of sound before (the start of a track has the network)
static uint8_t volume = 0;            // attenuation in 0.5 dB steps (0 = full)
// the spectrum under the cover (AUDIO_GET_VIS of the ESP, Korochinskiy PR #9)
static vis_t vis;
static uint8_t vis_raw[20];
static uint8_t vis_none;              // the firmware has no AUDIO_GET_VIS: no analyzer
static uint8_t vis_live;              // levels came for this track
static uint32_t vis_f;                // the FT frame of the last vis_step
static uint16_t vol_shown;            // frames to show the volume
static uint16_t idle;                 // frames since the cursor moved
static zf_info_t esp;
static zf_audio_t au;
static char ip[16];
static char t1[128], t2[128], t3[64], line[96];   // line: the debug line, 93 at most
static char url_buf[300];
#ifdef TEST_JSON
static uint8_t fake_play, no_cover;
#endif
uint8_t dbg_cover = 0xEE;            // the last net_cover result (emu_dbg)
uint16_t dbg_dl, dbg_dl_max;         // REG_CMD_DL after the last frame, the most seen
uint16_t dbg_draws;
static uint8_t dbg_show;             // D: the debug line
static uint8_t video_fault;
static uint8_t draw_ok;

// ---- drawing helpers

static void color(uint32_t rgb) { ft_c(0x04000000UL | rgb); }

static void rect(int16_t x0, int16_t y0, int16_t x1, int16_t y1, uint8_t r, uint32_t rgb)
{
  color(rgb);
  ft_c(DL_LINE_WIDTH(r ? r * 16 : 8));
  ft_c(DL_BEGIN(FT_RECTS));
  ft_v2f(x0 + r, y0 + r);
  ft_v2f(x1 - r, y1 - r);
  ft_c(DL_END());
}

static void text(uint8_t f, int16_t x, int16_t y, uint16_t opt, uint32_t rgb, const char *s)
{
  color(rgb);
#if defined(NO_FONTS) || defined(NO_FONTTEXT)
  ft_text(x, y, 26 + f, opt, s);
#else
  font_text(f, x, y, opt, s);
#endif
}

// a filled triangle pointing right (dir 1) or left (dir 0), w wide, h high, its box at x, y: an edge
// strip filled towards its base, cut to the box by the scissor (antialiased edges)
static void tri(int16_t x, int16_t y, uint8_t w, uint8_t h, uint8_t dir)
{
  ft_c(DL_SCISSOR_XY(x, y));
  ft_c(DL_SCISSOR_SIZE(w, h));
  ft_c(DL_BEGIN(dir ? FT_EDGE_STRIP_L : FT_EDGE_STRIP_R));
  ft_v2f(dir ? x : x + w, y);
  ft_v2f(dir ? x + w : x, y + h / 2);
  ft_v2f(dir ? x : x + w, y + h);
  ft_c(DL_END());
  ft_c(DL_SCISSOR_XY(0, 0));
  ft_c(DL_SCISSOR_SIZE(2048, 2048));
}

// the mark of the row at the cursor: a dot
static void dot(int16_t x, int16_t y, uint8_t r, uint32_t rgb)
{
  color(rgb);
  ft_c(DL_POINT_SIZE(r * 16));
  ft_c(DL_BEGIN(FT_POINTS));
  ft_v2f(x, y);
  ft_c(DL_END());
}

static void play_icon(int16_t x, int16_t y, uint8_t size, uint8_t pause)
{
  if (pause) {
    rect(x, y, x + size / 3, y + size, 1, C_TEXT);
    rect(x + size * 2 / 3, y, x + size, y + size, 1, C_TEXT);
  } else {
    color(C_TEXT);
    tri(x + size / 6, y, size * 5 / 6, size, 1);
  }
}

// prev (dir 0) / next (dir 1): a triangle and a bar
static void skip_icon(int16_t x, int16_t y, uint8_t size, uint8_t dir)
{
  color(C_TEXT);
  tri(dir ? x : x + 4, y, size - 4, size, dir);
  rect(dir ? x + size - 3 : x, y, dir ? x + size : x + 3, y + size, 1, C_TEXT);
}

// back (dir 0) / on (dir 1) by 10 s: two triangles, centred on cx
static void seek_icon(int16_t cx, int16_t y, uint8_t h, uint8_t dir, uint32_t rgb)
{
  uint8_t w = h * 2 / 3;
  color(rgb);
  tri(cx - w, y, w, h, dir);
  tri(cx, y, w, h, dir);
}

static void bar(int16_t x0, int16_t y, int16_t x1, uint8_t h, uint32_t done, uint32_t all, uint32_t rgb)
{
  int16_t x = all ? x0 + (int16_t)((uint32_t)(x1 - x0) * (done > all ? all : done) / all) : x0;
  rect(x0, y, x1, y + h, h / 2, C_TRACK);
  if (x > x0 + h) rect(x0, y, x, y + h, h / 2, rgb);
}

static uint32_t frames(void) { return ft_frames(); }

static void spinner(int16_t cx, int16_t cy)
{
  ft_spin(cx, cy, C_TRACK, C_ACCENT, 0x8A3A1EUL);
}

// a square RGB565 bitmap of side src in RAM_G at addr, drawn size x size (bilinear when scaled)
static void bitmap(uint32_t addr, uint16_t src, int16_t x, int16_t y, uint16_t size)
{
  uint32_t a = (uint32_t)src * 256 / size;
  color(0xFFFFFFUL);
  ft_c(DL_BITMAP_HANDLE(0));
  ft_c(DL_BITMAP_SOURCE(addr));
  ft_c(DL_BITMAP_LAYOUT(FT_RGB565, src * 2, src));
  if (src != size) {                  // SDCC 4.2: a variable filter bit made "set 0, iyh"
    ft_c(DL_BITMAP_SIZE(1, 0, 0, size, size));
    ft_c(DL_BITMAP_TRANSFORM_A(a));
    ft_c(DL_BITMAP_TRANSFORM_E(a));
  } else ft_c(DL_BITMAP_SIZE(0, 0, 0, size, size));
  ft_c(DL_BEGIN(FT_BITMAPS));
  ft_v2f(x, y);
  ft_c(DL_END());
  if (src != size) { ft_c(DL_BITMAP_TRANSFORM_A(256)); ft_c(DL_BITMAP_TRANSFORM_E(256)); }
}

// the cover of a panel: the bitmap, or a placeholder with a note
static void cover(int16_t x, int16_t y, uint16_t size, uint8_t ok, uint32_t addr, uint16_t src)
{
  if (ok) { bitmap(addr, src, x, y, size); return; }
  rect(x, y, x + size, y + size, 8, C_TRACK);
  text(size > 200 ? FONT_L : FONT_S, x + size / 2, y + size / 2 - (size > 200 ? 20 : 14),
       OPT_CENTERX, C_DIM, "♪");
}

static uint8_t big_here(uint16_t r) { return big_ok && big_of == r; }

// ---- parts

static void begin(void)
{
  dlc_frame_begin(); draw_ok = 0;
  ft_spin_off();                      // spinner() turns it on again in a frame that has one
  ft_c(CMD_DLSTART);
  ft_c(DL_CLEAR_COLOR_RGB(0x12, 0x14, 0x1F));
  ft_c(DL_CLEAR(1, 1, 1));
  ft_c(DL_VERTEX_FORMAT(0));
#ifndef NO_FONTS
  font_dl();
#endif
#ifndef NO_GRAD
  ft_gradient(0, 0, C_TOP, 0, H, C_BOTTOM);
#endif
}

static void end(void)
{
  if (dbg_show) {                      // the debug line: ROM font, top left over the logo
    char *p = fmt_str(line, "faults ");
    p = fmt_u32(p, ft_faults);
    p = fmt_str(p, " draws ");
    p = fmt_u32(p, dbg_draws);
    p = fmt_str(p, " dl ");
    p = fmt_u32(p, dbg_dl_max);
    p = fmt_str(p, " cov #");
    p = fmt_hex8(p, dbg_cover);
    p = fmt_str(p, "/");
    p = fmt_hex8(p, cov_status);
    p = fmt_str(p, " ");
    p = fmt_ascii(p, cov_host, 20);    // a long mirror name overran line[]
    p = fmt_str(p, " au ");
    p = fmt_u32(p, au.state);
    p = fmt_str(p, " f#");
    p = fmt_hex8(p, au.flags);
    p = fmt_str(p, " e#");
    p = fmt_hex8(p, au.error);
    p = fmt_str(p, " buf ");
    fmt_u32(p, au.buffered);
    rect(0, 0, W, 18, 0, 0x000000UL);
    color(0xFFFF00UL);
    ft_text(4, 2, 26, 0, line);
  }
  draw_ok = dlc_frame_end();
}

// ---- the views

static const char *const genres[] = {
  "Electronic", "House", "Techno", "Tech House", "Deep House", "Trance", "Drum & Bass", "Dubstep",
  "Trap", "Hip-Hop/Rap", "Pop", "Rock", "Alternative", "Metal", "Punk", "Experimental", "Ambient",
  "Downtempo", "Lo-Fi", "Jazz", "Funk", "R&B/Soul", "Disco", "Electro", "Future Bass",
  "Future House", "Progressive House", "Tropical House", "Hardstyle", "Glitch Hop", "Jungle",
  "Moombahton", "Dancehall", "Reggae", "Latin", "World", "Folk", "Acoustic", "Country", "Blues",
  "Classical", "Soundtrack", "Vaporwave", "Hyperpop", "Jersey Club", "Devotional", "Kids",
  "Comedy", "Spoken Word", "Podcasts", "Audiobooks",
};
#define GENRES (sizeof genres / sizeof genres[0])
static const char *const periods[3] = { "week", "month", "allTime" };
static const char *const period_ru[3] = { "за неделю", "за месяц", "за всё время" };

static uint8_t is_list(void) { return view != V_GENRES; }
#define REC(i) LIST_REC(list_cur, (i))

// Cache keys; transaction/epoch handling lives in dlcache.c.
static uint16_t hk;

static void hk_b(uint8_t b) { hk = ((hk << 1) | (hk >> 15)) ^ b; }
static void hk_w(uint16_t w) { hk_b((uint8_t)w); hk_b(w >> 8); }
static void hk_s(const char *s, uint8_t n) { while (n-- && *s) hk_b((uint8_t)*s++); }

static void header(void)
{
  static const char *const tabs[3] = { "Тренды", "Поиск", "Жанры" };
  uint8_t i;
  int16_t x = 120, w;
  hk = 0; hk_b(tab); hk_b(state); hk_s(wcfg.ssid, 40);
  if (!dlc_begin(DLC_HEADER, hk)) return;
  text(FONT_S, 18, 7, 0, C_TEXT, "audius");          // twice, a pixel apart: bold
  text(FONT_S, 19, 7, 0, C_TEXT, "audius");
  for (i = 0; i < 3; i++) {
    w = font_width(FONT_XS, tabs[i]);
    text(FONT_XS, x, 12, 0, i == tab ? C_TEXT : C_DIM, tabs[i]);
    if (i == tab) rect(x, 36, x + w, 38, 1, C_ACCENT);
    x += w + 20;
  }
  // the network: a dot and the name of the Wi-Fi
  color(state == ST_NOWIFI || state == ST_NOESP || state == ST_NOJOIN ? C_BAD : C_OK);
  ft_c(DL_POINT_SIZE(4 * 16));
  ft_c(DL_BEGIN(FT_POINTS));
  ft_v2f(W - 18, 22);
  ft_c(DL_END());
  if (wcfg.ssid[0]) {
    cp_from_utf8(t3, wcfg.ssid, 40);
    text(FONT_XS, W - 28, 13, OPT_RIGHTX, C_DIM, font_fit(FONT_XS, t3, 100, line, sizeof line));
  }
  rect(0, 44, W, 45, 0, C_PANEL);
  dlc_end(DLC_HEADER);
}

// a message: two lines and an optional spinner, centred at cx
static void message(int16_t cx, const char *a, const char *b, uint8_t spin)
{
  int16_t cy = 200;
  if (spin) { spinner(cx, cy - 40); cy += 4; }
  text(FONT_S, cx, cy, OPT_CENTERX, C_TEXT, a);
  if (b) text(FONT_XS, cx, cy + 30, OPT_CENTERX, C_DIM, b);
}

static void track_strings(uint16_t r)
{
  track_t *t = track_at(r);
  cp_from_utf8(t1, t->title, 120);
  cp_from_utf8(t2, t->artist, 60);
}

// the title row of the view: what it is on the left, its keys on the right
static void title_row(void)
{
  const char *keys = 0;
  char *p;
  int16_t y = TITLE_Y;
  switch (view) {
  case L_TREND:
    fmt_str(fmt_str(line, "Популярное "), period_ru[period]);
    keys = "T — период";
    break;
  case L_SEARCH:
    rect(8, y, LIST_W - 6, y + 28, 4, sfocus ? C_SEL : C_PANEL);
    if (sfocus) rect(8, y + 26, LIST_W - 6, y + 28, 1, C_ACCENT);
    if (qlen) {
      font_fit(FONT_XS, query, LIST_W - 80, line, sizeof line);
      text(FONT_XS, 20, y + 4, 0, C_TEXT, line);
      if (sfocus && (frames() & 32)) {
        int16_t x = 21 + font_width(FONT_XS, line);
        rect(x, y + 6, x + 2, y + 22, 0, C_ACCENT);
      }
    } else {
      text(FONT_XS, 20, y + 4, 0, C_DIM, sfocus ? "Название или исполнитель" : "Поиск: F2");
      if (sfocus && (frames() & 32)) rect(19, y + 6, 21, y + 22, 0, C_ACCENT);
    }
    if (sfocus) text(FONT_T, LIST_W - 18, y + 6, OPT_RIGHTX, C_DIM, kbd.rus ? "РУС" : "LAT");
    return;
  case L_GENRE:
    p = fmt_str(line, genres[genre_i]);
    p = fmt_str(p, " · ");
    fmt_str(p, period_ru[period]);
    keys = "Esc — жанры";
    break;
  case L_ARTIST:
    fmt_str(line, artist);
    keys = "Esc — назад";
    break;
  default:
    fmt_str(line, "Жанры");
    keys = "Enter — популярное жанра";
  }
  text(FONT_XS, LIST_W - 16, y + 8, OPT_RIGHTX, C_DIM, keys);
  font_fit(FONT_S, line, LIST_W - 40 - font_width(FONT_XS, keys), t3, sizeof t3);
  text(FONT_S, 18, y + 4, 0, C_TEXT, t3);
}

static void scroll_mark(uint16_t first, uint16_t count)
{
  if (count > ROWS) {                   // where the page is in the list
    uint16_t h = (ROWS * ROW_H) * ROWS / count;
    uint16_t y0 = ROW_Y + (uint32_t)(ROWS * ROW_H - h) * first / (count - ROWS);
    rect(LIST_W - 3, y0, LIST_W - 1, y0 + h, 1, C_TRACK);
  }
}

static void list(void)
{
  uint16_t i, y, n, tw, r;
  track_t *t;
  uint8_t sel = !(view == L_SEARCH && sfocus);
  if (!track_count) {
    if (err_of[list_cur]) {
      fmt_str(fmt_hex8(fmt_str(t3, "Audius не ответил (код #"), err_of[list_cur]), ")");
      message(LIST_W / 2, t3, "R — попробовать снова", 0);
    } else if (view == L_SEARCH && !loaded_of[L_SEARCH])
      message(LIST_W / 2, "Что ищем?", "Напечатайте и нажмите Enter", 0);
    else message(LIST_W / 2, "Ничего не нашлось", view == L_SEARCH ? "Попробуйте другие слова" : 0, 0);
    return;
  }
  for (n = 0; n < ROWS && top + n < track_count; n++) {
    i = top + n;
    r = REC(i);
    y = ROW_Y + n * ROW_H;
    if (i == cursor && sel) {
      rect(8, y, LIST_W - 6, y + ROW_H - 3, 4, C_SEL);
      dot(20, y + (ROW_H - 3) / 2, 3, C_ACCENT);
    }
    t = track_at(r);
    fmt_mss(line, t->duration);
    tw = font_width(FONT_T, line);
    text(FONT_T, LIST_W - 16, y + 3, OPT_RIGHTX, C_DIM, line);
    fmt_u32(line, i + 1);
    text(FONT_T, 54, y + 3, OPT_RIGHTX, r == prec ? C_ACCENT : C_DIM, line);
    track_strings(r);
    text(FONT_XS, 64, y + 1, 0, r == prec ? C_ACCENT : C_TEXT,
         font_fit(FONT_XS, t1, LIST_W - 16 - 10 - tw - 64, line, sizeof line));
    text(FONT_T, 64, y + 19, 0, C_DIM, font_fit(FONT_T, t2, LIST_W - 64 - 24, line, sizeof line));
  }
  if (more_now) text(FONT_XS, LIST_W / 2, BAR_Y - 22, OPT_CENTERX, C_DIM, "Загружаю ещё…");
  scroll_mark(top, track_count);
}

static void genre_list(void)
{
  uint8_t n, g;
  uint16_t y;
  for (n = 0; n < ROWS && gtop + n < GENRES; n++) {
    g = gtop + n;
    y = ROW_Y + n * ROW_H;
    if (g == gcur) {
      rect(8, y, LIST_W - 6, y + ROW_H - 3, 4, C_SEL);
      dot(20, y + (ROW_H - 3) / 2, 3, C_ACCENT);
    }
    text(FONT_XS, 32, y + 6, 0, g == genre_i && loaded_of[L_GENRE] ? C_ACCENT : C_TEXT, genres[g]);
  }
  scroll_mark(gtop, GENRES);
}

static void panel(void)
{
  track_t *t;
  char *p;
  int16_t x = PANEL_X + 10, y;
  uint16_t r;
  rect(PANEL_X, TITLE_Y - 2, W - 10, BAR_Y - 10, 10, C_PANEL);
  if (!is_list()) {
    text(FONT_L, PANEL_X + (W - 10 - PANEL_X) / 2, 150, OPT_CENTERX, C_TEXT,
         font_fit(FONT_L, genres[gcur], W - 30 - PANEL_X, line, sizeof line));
    fmt_str(fmt_str(line, "популярное "), period_ru[period]);
    text(FONT_XS, PANEL_X + (W - 10 - PANEL_X) / 2, 196, OPT_CENTERX, C_DIM, line);
    text(FONT_XS, PANEL_X + (W - 10 - PANEL_X) / 2, BAR_Y - 40, OPT_CENTERX, C_DIM, "Enter — выбрать");
    return;
  }
  if (!track_count) return;
  r = REC(cursor);
  cover(PANEL_X + (W - 10 - PANEL_X - 150) / 2, TITLE_Y + 10, 150, big_here(r), BIG_ADDR, 480);
  track_strings(r);
  y = TITLE_Y + 170;
  font_wrap2(FONT_S, t1, W - 20 - x, line, t3, sizeof t3);
  text(FONT_S, x, y, 0, C_TEXT, line);
  if (t3[0]) { y += 24; text(FONT_S, x, y, 0, C_TEXT, t3); }
  y += 28;
  text(FONT_XS, x, y, 0, C_ACCENT, font_fit(FONT_XS, t2, W - 20 - x, line, sizeof line));
  t = track_at(r);
  p = fmt_mss(line, t->duration);
  p = fmt_str(p, "  ·  ");
  p = fmt_u32(p, t->plays);
  fmt_str(p, " прослуш.");
  text(FONT_XS, x, y + 24, 0, C_DIM, font_fit(FONT_XS, line, W - 20 - x, t3, sizeof t3));
  if (t->genre[0]) {
    cp_from_utf8(t3, t->genre, 30);
    text(FONT_XS, x, y + 46, 0, C_DIM, t3);
  }
  if (view != L_ARTIST)
    text(FONT_XS, PANEL_X + (W - 10 - PANEL_X) / 2, BAR_Y - 62, OPT_CENTERX, C_DIM, "A — треки автора");
  text(FONT_XS, PANEL_X + (W - 10 - PANEL_X) / 2, BAR_Y - 40, OPT_CENTERX, C_DIM, "Enter — слушать");
}

static uint16_t elapsed(void)
{
  if (seek_wait) return seek_to;
#ifdef TEST_JSON
  if (fake_play) return seek_step(pbase, (int16_t)((frames() - pt0) / 60), track_at(prec)->duration);
#endif
  {
    uint32_t f;                      // frames played (60 a second)
    uint16_t e, d;
    if (!au.rate) return pbase;
    f = au.played / au.rate * 60 + au.played % au.rate * 60 / au.rate;
    // since the last poll the time goes on by the frames (no poll while a GET runs: the ESP
    // drops commands), so the seconds come evenly
    if (pstate == P_PLAY && !paused && au.state == 2) f += frames() - au_f;
    e = pbase + (uint16_t)(f / 60);
    d = pdur;
    if (d && e > d) e = d;
    return e;
  }
}

// the track played can seek: the firmware, the server (ranges), the decoder, a length
static uint8_t can_seek(void)
{
#ifdef TEST_JSON
  if (fake_play) return fake_play == 1;
#endif
  return prec != 0xFFFF && pstate == P_PLAY && pfile && (au.flags & ZF_AF_SEEKABLE) && au.length
         && track_at(prec)->duration;
}

// the time played, " · перемотка…" while a seek waits for its sound
static void time_text(char *d)
{
  d = fmt_mss(d, elapsed());
  if (seeking || seek_wait) fmt_str(d, "  ·  перемотка…");
}

// the state of the player instead of the time, or NULL while it plays
static const char *pstatus(void)
{
  if (pstate == P_CONNECT || pstate == P_RESOLVE) return "соединение…";
  if (pstate == P_FAIL) {
    fmt_hex8(fmt_str(t3, "нет потока #"), pfail);
    return t3;
  }
  return 0;
}

static void player_bar(void)
{
  track_t *t;
  char *p;
  rect(0, BAR_Y, W, H, 0, C_BAR);
  if (prec == 0xFFFF) {
    text(FONT_XS, 18, BAR_Y + 15, 0, C_DIM, view == L_SEARCH && sfocus ?
         "Enter — искать   Ins — рус / лат   Вниз — к списку   F1 / F3 — вкладки" :
         "F1–F3 — вкладки   Вверх / вниз — выбор   Enter — слушать   Tab — плеер");
    return;
  }
  play_icon(18, BAR_Y + 15, 18, !paused);
  track_strings(prec);
  font_fit(FONT_XS, t1, 300, t3, sizeof t3);
  text(FONT_XS, 50, BAR_Y + 6, 0, C_TEXT, t3);
  text(FONT_XS, 50 + font_width(FONT_XS, t3) + 8, BAR_Y + 6, 0, C_DIM,
       font_fit(FONT_XS, t2, 440 - font_width(FONT_XS, t3), line, sizeof line));
  t = track_at(prec);
  bar(50, BAR_Y + 32, 500, 4, elapsed(), t->duration, C_ACCENT);
  if (pstatus()) {
    text(FONT_XS, W - 18, BAR_Y + 24, OPT_RIGHTX, pstate == P_FAIL ? C_BAD : C_DIM, pstatus());
    return;
  }
  time_text(line);
  p = fmt_str(line + strlen(line), " / ");
  fmt_mss(p, t->duration);
  text(FONT_XS, W - 18, BAR_Y + 24, OPT_RIGHTX, C_DIM, line);
}

static void browse(void)
{
  begin();
  header();
  switch (state) {
  case ST_LOADING: message(W / 2, "Загружаю…", "discoveryprovider.audius.co", 1); break;
  case ST_NOESP: message(W / 2, "ZiFi32 не отвечает", "Нужна плата с ESP32: Karabas Mini G или ZX Evolution + ZiFi32", 0); break;
  case ST_NOWIFI:
    message(W / 2, "Нет настроек Wi-Fi", "Нет /zifi/gopher.ini на SD: задайте сеть в karabas gopher (F9 — Wi-Fi)", 0);
    break;
  case ST_JOINING:
  case ST_NOJOIN:
    cp_from_utf8(t3, wcfg.ssid, 40);
    fmt_str(fmt_str(fmt_str(line, "Сеть «"), t3), state == ST_JOINING ? "»" : "» из /zifi/gopher.ini.  R — ещё раз");
    message(W / 2, state == ST_JOINING ? "Подключаюсь к Wi-Fi…" : "Не удалось подключиться к Wi-Fi", line,
            state == ST_JOINING);
    break;
  case ST_ERROR:
    fmt_str(fmt_hex8(fmt_str(t3, "Audius не ответил (код #"), err_code), ")");
    message(W / 2, t3, "R — попробовать снова", 0);
    break;
  default:
    title_row();
    if (is_list()) list(); else genre_list();
    panel();
  }
  player_bar();
  end();
}

// the record the playing screen shows: the player's, else the cursor's; 0xFFFF none
static uint16_t shown_rec(void)
{
  if (prec != 0xFFFF) return prec;
  return is_list() && track_count ? REC(cursor) : 0xFFFF;
}

// ---- the spectrum: 16 bars of 10 px under the cover in the accent, white caps over them
#define VIS_X 32
#define VIS_Y 318
#define VIS_W 10
#define VIS_STEP 15

static void vis_draw(void)
{
  uint8_t i;
  int16_t x;
  if (dlc_begin(DLC_VIS, 0)) {        // the base lines
    ft_c(DL_LINE_WIDTH(16));          // 1 px: under a pixel the FT812 draws the rects at half brightness
    color(C_TRACK);
    ft_c(DL_BEGIN(FT_RECTS));
    for (i = 0, x = VIS_X; i < VIS_BANDS; i++, x += VIS_STEP) {
      ft_v2f(x, VIS_Y + VIS_H - 2);
      ft_v2f(x + VIS_W - 1, VIS_Y + VIS_H - 1);
    }
    dlc_end(DLC_VIS);
  }
  color(C_ACCENT);
  for (i = 0, x = VIS_X; i < VIS_BANDS; i++, x += VIS_STEP)
    if (vis.h[i]) {
      ft_v2f(x, VIS_Y + VIS_H - vis.h[i]);
      ft_v2f(x + VIS_W - 1, VIS_Y + VIS_H - 1);
    }
  color(C_TEXT);
  for (i = 0, x = VIS_X; i < VIS_BANDS; i++, x += VIS_STEP)
    if (vis.cap[i] > vis.h[i] + 1) {
      ft_v2f(x, VIS_Y + VIS_H - vis.cap[i]);
      ft_v2f(x + VIS_W - 1, VIS_Y + VIS_H - vis.cap[i] + 1);
    }
  ft_c(DL_END());
}

// once a frame: the levels while the playing screen shows the track that plays
static void vis_job(void)
{
  uint8_t n, r;
  if (screen != SCR_PLAYING || prec == 0xFFFF || shown_rec() != prec || pstate != P_PLAY || vis_none) {
    if (vis_live) { vis_live = 0; vis_clear(&vis); }
    return;
  }
  if ((r = zf_audio_vis(vis_raw)) == ZF_BUSY) {
    if (zf_vis_sideband()) return;     // the GET has just ended: the next poll has levels
    // a GET runs and the firmware takes no AUDIO_GET_VIS then (older than 2026.12.06-ft): the bars
    // fall as in silence, rise again after it
    memset(vis_raw, 0, VIS_BANDS);
  } else if (r != ZF_OK) {
    if (zf_last_status() == ZF_ERR_INV_COMMAND) vis_none = 1;
    return;
  }
  // a step a frame (60 Hz) whatever the time a pass of the main loop takes
  n = (uint8_t)(frames() - vis_f);
  vis_f += n;
  if (!vis_live || n > 8) n = 1;
  vis_live = 1;
  while (n--) vis_step(&vis, vis_raw);
}

static void playing_screen(void)
{
  track_t *t;
  char *p;
  int16_t x = 300, y;
  uint16_t r = shown_rec(), pi;
  uint8_t me = r == prec;
  begin();
  header();
  if (r == 0xFFFF) { player_bar(); end(); return; }
  cover(32, 66, 240, big_here(r), BIG_ADDR, 480);
  if (me && vis_live) vis_draw();
  // the title, the artist, the genre and plays, the length
  t = track_at(r);
  hk = r; hk_s(t->id, sizeof t->id); hk_w(t->duration); hk_w((uint16_t)t->plays); hk_w(t->plays >> 16);
  if (dlc_begin(DLC_TRACK, hk)) {
    track_strings(r);
    font_wrap2(FONT_L, t1, W - 24 - x, line, t3, sizeof t3);
    y = 66;
    text(FONT_L, x, y, 0, C_TEXT, line);
    if (t3[0]) { y += 36; text(FONT_L, x, y, 0, C_TEXT, t3); }
    y += 46;
    text(FONT_S, x, y, 0, C_ACCENT, font_fit(FONT_S, t2, W - 24 - x, line, sizeof line));
    t = track_at(r);
    y += 30;
    p = line;
    if (t->genre[0]) {
      cp_from_utf8(t3, t->genre, 30);
      p = fmt_str(p, t3);
      p = fmt_str(p, "  ·  ");
    }
    p = fmt_u32(p, t->plays);
    fmt_str(p, " прослушиваний");
    text(FONT_XS, x, y, 0, C_DIM, font_fit(FONT_XS, line, W - 24 - x, t3, sizeof t3));
    t = track_at(r);
    fmt_mss(line, t->duration);
    text(FONT_XS, W - 24, 266, OPT_RIGHTX, C_DIM, line);
    dlc_end(DLC_TRACK);
  }
  // the progress
  t = track_at(r);
  bar(x, 254, W - 24, 6, me ? elapsed() : 0, t->duration, C_ACCENT);
  if (me && pstatus()) text(FONT_XS, x, 266, 0, pstate == P_FAIL ? C_BAD : C_DIM, pstatus());
  else {
    if (me) time_text(line); else fmt_mss(line, 0);
    text(FONT_XS, x, 266, 0, C_DIM, line);
  }
  // the controls: the track before, 10 s back, play / pause, 10 s on, the track after
  pi = me && can_seek();
  if (dlc_begin(DLC_CONTROLS, (me && !paused) | pi << 1)) {
    skip_icon(x + 19, 318, 22, 0);
    seek_icon(x + 94, 320, 18, 0, pi ? C_TEXT : C_TRACK);
    text(FONT_XS, x + 94, 344, OPT_CENTERX, pi ? C_DIM : C_TRACK, "10 с");
    color(C_ACCENT);
    ft_c(DL_POINT_SIZE(30 * 16));
    ft_c(DL_BEGIN(FT_POINTS));
    ft_v2f(x + 158, 329);
    ft_c(DL_END());
    play_icon(x + 146, 317, 24, me && !paused);
    seek_icon(x + 222, 320, 18, 1, pi ? C_TEXT : C_TRACK);
    text(FONT_XS, x + 222, 344, OPT_CENTERX, pi ? C_DIM : C_TRACK, "10 с");
    skip_icon(x + 275, 318, 22, 1);
    dlc_end(DLC_CONTROLS);
  }
  if (vol_shown) {
    if (volume) {
      p = fmt_str(line, "Громкость –");
      p = fmt_u32(p, volume / 2);
      fmt_str(p, volume & 1 ? ",5 дБ" : " дБ");
    } else fmt_str(line, "Громкость: полная");
    text(FONT_XS, x + 158, 366, OPT_CENTERX, C_DIM, line);
  }
  // what is next in the list of the track, the keys
  pi = r % TRACKS_MAX;
  hk = 0;
  if (IN_LIST(r) && pi + 1 < list_n[r / TRACKS_MAX]) { t = track_at(r + 1); hk = r + 1; hk_s(t->id, sizeof t->id); }
  if (dlc_begin(DLC_BOTTOM, hk)) {
    if (IN_LIST(r) && pi + 1 < list_n[r / TRACKS_MAX]) {
      track_strings(r + 1);
      p = fmt_str(line, "Далее: ");
      font_fit(FONT_XS, t2, 140, t3, sizeof t3);
      p = fmt_str(p, t3);
      p = fmt_str(p, " — ");
      font_fit(FONT_XS, t1, W - 24 - x - font_width(FONT_XS, line), p, (uint8_t)(sizeof line - (p - line)));
      text(FONT_XS, x, 392, 0, C_DIM, line);
    }
    rect(0, BAR_Y, W, H, 0, C_BAR);
    text(FONT_XS, 18, BAR_Y + 5, 0, C_DIM, "Влево / вправо — 10 с   Shift — минута   Home — в начало   Пробел — пауза");
    text(FONT_XS, 18, BAR_Y + 25, 0, C_DIM, "Ctrl + влево / вправо — трек   Tab — список   S — стоп   +/– — звук");
    dlc_end(DLC_BOTTOM);
  }
  end();
}

// ---- the flow

static void draw(void)
{
  if (screen == SCR_PLAYING) playing_screen();
  else browse();
}

static void wait_draw(void)        // one frame drawn now (while something slow follows)
{
  while (!ft_idle()) ;
  draw();
  while (!ft_idle()) ;
  ft_busy();
}

// the network: joined at once when the ESP is not on it. AP_CONNECT ends before the address comes
// (about 11 s after an ESP reset, which every core start makes): the state is polled up to 20 s
static void connect(void)
{
  uint8_t ns = zf_netstate(), i;
  uint32_t t;
  if (ns != 2) {
    if (!wifi_cfg_read() || !wcfg.autoconn) { state = ST_NOWIFI; return; }
    state = ST_JOINING;
    wait_draw();
    zf_join(wcfg.ssid, wcfg.pass);
    for (i = 0; i < 20 && (ns = zf_netstate()) != 2; i++)
      for (t = frames(); frames() - t < 60; ) {
        ft_busy();
        if (!ft_wait_frame(frames())) { video_fault = VIDEO_STALLED; return; }
      }
  }
  ip[0] = 0;
  if (ns == 2) zf_own_ip(ip);
  state = ns == 2 ? ST_OK : ST_NOJOIN;
}

static void forget_covers(void)
{
  big_of = 0xFFFF;
}

// the request of list l at its offset, into url_buf (RAM: bank 2 cannot see this bank)
static void list_url(uint8_t l)
{
  char *p = fmt_str(url_buf, API_BASE);
  switch (l) {
  case L_TREND:
  case L_GENRE:
    p = fmt_str(p, "/tracks/trending?time=");
    p = fmt_str(p, periods[period]);
    if (l == L_GENRE) { p = fmt_str(p, "&genre="); p = fmt_urlenc(p, genres[genre_i]); }
    break;
  case L_SEARCH:
    p = fmt_str(p, "/tracks/search?query=");
    p = fmt_urlenc(p, query);
    break;
  default:
    p = fmt_str(p, "/users/");
    p = fmt_str(p, artist_id);
    p = fmt_str(p, "/tracks?sort=date");
  }
  p = fmt_str(p, "&limit=20&offset=");
  p = fmt_u32(p, off_of[l]);
  fmt_str(p, "&" APP_NAME_Q);
}


// list l is fetched again: a cover of its old records is not theirs any more; the playing track
// keeps its record in SOLO_REC (it plays to its end, no next one)
static void list_gone(uint8_t l)
{
  uint8_t k;
  if (big_of / TRACKS_MAX == l) big_of = 0xFFFF;
  if (prec == 0xFFFF || prec / TRACKS_MAX != l) return;
  for (k = 0; k < 4; k++) {                 // 512 bytes through t1, 128 at a time
    memcpy(t1, (uint8_t *)track_at(prec) + k * 128, 128);
    memcpy((uint8_t *)track_at(SOLO_REC) + k * 128, t1, 128);
  }
  prec = SOLO_REC;
}

// list l from the start, or its next page (more)
static void fetch_list(uint8_t l, uint8_t more)
{
  uint16_t had;
  list_cur = l;
  if (!more) { off_of[l] = 0; cur_of[l] = top_of[l] = 0; list_n[l] = 0; list_gone(l); }
  had = list_n[l];
  if (more) more_now = 1; else state = ST_LOADING;
  wait_draw();
  list_url(l);
  net_fetch(url_buf, more);
  more_now = 0;
  if (state == ST_LOADING) state = ST_OK;
  err_of[l] = fetch.err ? (fetch.status ? fetch.status : fetch.err) : 0;
  loaded_of[l] = 1;
  off_of[l] += 20;
  more_of[l] = !fetch.err && list_n[l] > had && list_n[l] < TRACKS_MAX;
}

// show view v (a list: fetched the first time)
static void show(uint8_t v)
{
  view = v;
  idle = 0;
  if (v == V_GENRES) return;
  list_cur = v;
  if (!loaded_of[v] && (v != L_SEARCH || qlen)) fetch_list(v, 0);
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
  idle = 0;
}

static void gmove(int16_t d)
{
  int16_t c = (int16_t)gcur + d;
  if (c < 0) c = 0;
  if (c >= (int16_t)GENRES) c = GENRES - 1;
  gcur = (uint8_t)c;
  if (gcur < gtop) gtop = gcur;
  if (gcur >= gtop + ROWS) gtop = gcur - ROWS + 1;
}

// the next source of the stream (stream.url, then the mirrors): AUDIO_URL; P_FAIL when none is left
static void try_source(void)
{
  const char *u;
  uint8_t r, st;
  while ((u = net_source(psrc)) != 0) {
    psrc++;
    // a file with ranges; an older firmware has the radio path only (no seek, no end)
    r = no_file_cmd ? ZF_ERROR : zf_audio_url_file(u);
    if (r && !no_file_cmd && zf_last_status() == ZF_ERR_INV_COMMAND) no_file_cmd = 1;
    pfile = !no_file_cmd;
    if (r && no_file_cmd) r = zf_audio_url(u);
    if (!r) { pstate = P_CONNECT; pt0 = frames(); return; }
    // Keep the actual ESP/protocol failure.  Previously pfail stayed zero
    // when every signed URL was rejected, so the UI misleadingly printed
    // "no stream #00" and hid errors such as an unsupported audio command.
    st = zf_last_status();
    pfail = st ? st : r;
    net_source_result(psrc - 1, 0);
  }
  zf_audio_stop();
  if (src_ahead) {                   // its signed URLs may be too old: once more from the API
    src_ahead = 0;
    stream_rec = 0xFFFF;
    pstate = P_RESOLVE;
    return;
  }
  pstate = P_FAIL;
}

// the cover of the track played (Enter, the next track): its 480x480 from the JPEG cache or the
// network, once, a few frames after the screen changed (it is drawn first)
static uint8_t cover_job(void)
{
  uint8_t st;
  // after the sound has started (or failed): its GET would hold the start of the stream back
  if (state != ST_OK || prec == 0xFFFF || big_of == prec || idle < 4 || switch_wait
      || (pstate != P_PLAY && pstate != P_FAIL)) return 0;
  st = net_cover_state(prec, 1);
#ifdef TEST_JSON
  if (no_cover) st = COV_NONE;
#endif
  if (st == COV_NET) return 0;       // a job of net_sched fetches it into the cache first
  big_ok = st != COV_NONE && (dbg_cover = net_cover(prec, BIG_ADDR, 1)) == 0;
  big_of = prec;
  return 1;
}

// track r is the one played from now on (the screens show it); net_sched fetches its stream
static void play_ui(uint16_t r)
{
  prec = r;
  paused = 0;
  memset(&au, 0, sizeof au);
  pfile = 0;
  pbase = 0;
  seek_wait = seeking = seek_tries = 0;
  switch_wait = 0;
  pre_stage = 0;
  src_ahead = 0;
  pdur = track_at(r)->duration;
  pstate = P_RESOLVE;
  net_job_cancel(r);                 // a job of another track gives up (its GET ends first)
}

// an ESP command now, or when the GET running has ended (the ESP would drop it)
static void esp_cmd(uint8_t w)
{
  if (zf_busy()) { want |= w; return; }
  want &= ~w;
  if (w == W_STOP) zf_audio_stop();
  else if (w == W_PAUSE) zf_audio_pause(paused);
  else zf_audio_volume(volume);
}

#ifdef TEST_JSON
static void play_net(void)
{
  fake_play = 1;
  pbase = 42;
  pt0 = frames();
  pstate = P_PLAY;
}
#endif

// the stream first (the sound starts sooner): net_sched; the big cover once it plays
static void play(uint16_t r)
{
  play_ui(r);
#ifdef TEST_JSON
  play_net();
#endif
}

// Ctrl+Left / Right: the screen shows track r at once, the old sound stops; the fetch waits until
// no switch came for SWITCH_DELAY (a run of keys, also those that came during a fetch, = one fetch)
static void switch_to(uint16_t r)
{
  if (!switch_wait) esp_cmd(W_STOP);
  play_ui(r);
  switch_wait = SWITCH_DELAY;
}

static void stop(void)
{
  esp_cmd(W_STOP);
  net_job_cancel(0xFFFF);
  prec = 0xFFFF;
  pstate = P_IDLE;
  switch_wait = 0;
#ifdef TEST_JSON
  fake_play = 0;
#endif
}

static uint8_t has_next(void)
{
  return prec != 0xFFFF && IN_LIST(prec) && prec % TRACKS_MAX + 1 < list_n[prec / TRACKS_MAX];
}

// the end of a track: the next one of its list, or the stop
static void track_ended(void)
{
  if (has_next()) play(prec + 1); else stop();
}

// Left / Right (d seconds), Home (to 0): the time gathers while the keys come, sent by do_seek
static void seek_key(int16_t d, uint8_t to_start)
{
  if (!can_seek()) return;
  if (!seek_wait) seek_to = elapsed();
  seek_to = to_start ? 0 : seek_step(seek_to, d, track_at(prec)->duration);
  seek_wait = SEEK_DELAY;
  seek_tries = 0;
}

// AUDIO_FLUSH from the byte of seek_to (a constant bit rate); the end = the next track
static void do_seek(void)
{
  uint16_t dur = track_at(prec)->duration;
#ifdef TEST_JSON
  if (fake_play) { pbase = seek_to; pt0 = frames(); return; }
#endif
  if (prec == 0xFFFF || pstate != P_PLAY) return;
  if (seek_to >= dur) { track_ended(); return; }
  if (zf_busy()) { seek_wait = 1; return; }     // after the GET (the ESP would drop it)
  if (!zf_audio_seek(seek_offset(au.length, dur, seek_to))) {
    pbase = seek_to;
    au.played = 0;                  // PLAYED counts from the seek; until the next poll
    au_f = frames();
    seeking = 1;
  } else if (++seek_tries < 5) {
    seek_wait = SEEK_DELAY;         // refused (the decoder not open yet): again
  }
}

// the player, about 4 times a second: a source that gives no sound in 20 s (or an error) -> the
// next one; the end of the track (the radio path would start it again) -> the next one of its list
static void poll_player(void)
{
  track_t *t;
  if (prec == 0xFFFF || pstate == P_IDLE || pstate == P_FAIL || pstate == P_RESOLVE || switch_wait)
    return;
#ifndef TEST_JSON
  if (zf_busy() || zf_audio_state(&au)) return;
#endif
  au_f = frames();
  if (pstate == P_CONNECT) {
    if (au.state == 2 || au.state == 3) { pstate = P_PLAY; play_f = frames(); net_source_result(psrc - 1, 1); }
    else if (au.state == 5 || (!au.buffered && frames() - pt0 > 20 * 60)) {   // an error / no data
      pfail = au.state == 5 && au.error ? au.error : 0xC2;
      net_source_result(psrc - 1, 0);
      try_source();
    }
    return;
  }
  if (seeking && (au.state >= 3 || (au.state == 2 && !(au.flags & ZF_AF_CONNECTING) && au.played))) seeking = 0;
  if (pfile) {
    // a file: the ESP tells the end
    if (au.state == 4) track_ended();
    else if (au.state == 5) { pfail = au.error ? au.error : 0xC2; pstate = P_FAIL; seeking = 0; seek_wait = 0; }
    return;
  }
  t = track_at(prec);
  if (t->duration && (uint32_t)(au.rate ? au.played / au.rate : 0) >= t->duration) track_ended();
}

// a command letter of the Latin or the Russian layout (the same key), lower case; 0 none
static uint8_t cmd(uint16_t k)
{
  uint8_t c = (uint8_t)K_CODE(k);
  if (k & (KM_CTRL | KM_ALT) || K_CODE(k) > 0xFF) return 0;
  switch (c) {
  case 0xEB: case 0x9B: return 's';    // ы
  case 0xAA: case 0x8A: return 'r';    // к
  case 0xE4: case 0x94: return 'a';    // ф
  case 0xA5: case 0x85: return 't';    // е
  case 0xA2: case 0x82: return 'd';    // в
  case 0xA7: case 0x87: return 'p';    // з
  }
  return c >= 'A' && c <= 'Z' ? c + 32 : c;
}

// a key of the search field: 1 taken
static uint8_t field_key(uint16_t k)
{
  uint16_t c = K_CODE(k);
  switch (c) {
  case K_ENTER:
    if (qlen) {
      fetch_list(L_SEARCH, 0);
      if (track_count) sfocus = 0;
    }
    return 1;
  case K_BS: if (qlen) query[--qlen] = 0; return 1;
  case K_ESC: qlen = 0; query[0] = 0; return 1;
  case K_DOWN: if (list_n[L_SEARCH]) sfocus = 0; return 1;
  case K_INS: kbd.rus ^= 1; return 1;
  }
  if (c >= 0x20 && c <= 0xFF && !(k & (KM_CTRL | KM_ALT))) {
    if (qlen < sizeof query - 1 && (qlen || c != ' ')) { query[qlen++] = (char)c; query[qlen] = 0; }
    return 1;
  }
  return 0;
}

static void key(uint16_t k)
{
  uint16_t c = K_CODE(k);
  uint8_t ch;
  // everywhere
  switch (c) {
  case K_F1: tab = TAB_TREND; screen = SCR_BROWSE; show(L_TREND); return;
  case K_F1 + 1: tab = TAB_SEARCH; screen = SCR_BROWSE; if (!list_n[L_SEARCH]) sfocus = 1; show(L_SEARCH); return;
  case K_F1 + 2: tab = TAB_GENRE; screen = SCR_BROWSE; show(loaded_of[L_GENRE] ? L_GENRE : V_GENRES); return;
  case K_F1 + 4: video_fault = VIDEO_MANUAL; return;
  case K_TAB: screen ^= 1; idle = 0; return;
  }
  if (screen == SCR_BROWSE && view == L_SEARCH && sfocus && state == ST_OK && field_key(k)) return;
  switch (c) {
  case K_UP:
    if (!is_list()) gmove(-1);
    else if (view == L_SEARCH && !cursor) sfocus = 1;
    else move(-1);
    return;
  case K_DOWN: if (is_list()) move(1); else gmove(1); return;
  case K_PGUP: if (is_list()) move(-ROWS); else gmove(-ROWS); return;
  case K_PGDN: if (is_list()) move(ROWS); else gmove(ROWS); return;
  case K_LEFT:
    if (k & KM_CTRL) { if (prec != 0xFFFF && IN_LIST(prec) && prec % TRACKS_MAX) switch_to(prec - 1); }
    else seek_key(k & KM_SHIFT ? -60 : -10, 0);
    return;
  case K_RIGHT:
    if (k & KM_CTRL) { if (has_next()) switch_to(prec + 1); }
    else seek_key(k & KM_SHIFT ? 60 : 10, 0);
    return;
  case K_HOME: seek_key(0, 1); return;
  case K_ESC:
    if (screen == SCR_PLAYING) screen = SCR_BROWSE;
    else if (view == L_ARTIST) show(back_view);
    else if (view == L_GENRE) show(V_GENRES);
    return;
  case K_ENTER:
    if (state != ST_OK) return;
    if (!is_list()) {
      if (gcur != genre_i || !loaded_of[L_GENRE]) { genre_i = gcur; loaded_of[L_GENRE] = 0; }
      show(L_GENRE);
    } else if (track_count) { play(REC(cursor)); screen = SCR_PLAYING; idle = 0; }
    return;
  case ' ':
    if (pstate == P_PLAY) { paused ^= 1; esp_cmd(W_PAUSE); }
    return;
  case '+': case '=':
    if (volume >= 4) volume -= 4; else volume = 0;
    esp_cmd(W_VOL);
    vol_shown = 120;
    return;
  case '-':
    if (volume < 80) volume += 4;
    esp_cmd(W_VOL);
    vol_shown = 120;
    return;
  }
  ch = cmd(k);
  switch (ch) {
  case 'd': dbg_show ^= 1; break;
  case 's': stop(); break;
  case 'r':
#ifndef TEST_JSON
    if (state != ST_NOESP && state != ST_OK) connect();
#endif
    if (state == ST_OK && is_list() && (view != L_SEARCH || qlen)) fetch_list(view, 0);
    break;
  case 't':
    if (view == L_TREND || view == L_GENRE || view == V_GENRES) {
      period = (period + 1) % 3;
      loaded_of[L_TREND] = loaded_of[L_GENRE] = 0;
      if (is_list() && state == ST_OK) fetch_list(view, 0);
    }
    break;
  case 'a':
    if (is_list() && view != L_ARTIST && track_count && state == ST_OK) {
      track_t *t = track_at(REC(cursor));
      if (!t->user_id[0]) break;
      strcpy(artist_id, t->user_id);
      cp_from_utf8(artist, t->artist, sizeof artist - 1);
      back_view = view;
      loaded_of[L_ARTIST] = 0;
      show(L_ARTIST);
    }
    break;
#ifdef TEST_JSON
  case '1': state = ST_LOADING; break;
  case '2': state = ST_NOWIFI; break;
  case '3': state = ST_ERROR; err_code = 0xB2; break;
  case '4': no_cover ^= 1; forget_covers(); break;
  case '0': state = ST_OK; break;
  case 'p': if (is_list() && track_count) play(REC(cursor)); break;
  case 'n': fake_play = fake_play == 1 ? 2 : 1; break;   // seek: on / off (an older ESP)
#endif
  }
}

#ifndef TEST_JSON
// 1: stream holds the sources of record r, fetched not too long ago (the URLs are signed)
static uint8_t stream_for(uint16_t r)
{
  return stream_rec == r && frames() - stream_f < STREAM_AGE
         && !memcmp(track_at(r)->id, stream_id, sizeof stream_id);
}

// the network jobs (net.c), one at a time, every pass of the main loop: the stream URL of the
// track to play, then its cover once the sound has come, then (after PRE_AFTER of sound) the stream
// and the cover of the next track ahead. The UI goes on meanwhile; ESP commands wait (esp_cmd).
static void net_sched(void)
{
  uint8_t t = net_job_step();
  uint16_t n;
  if (zf_busy()) return;
  if (want & W_STOP) esp_cmd(W_STOP);      // before a new stream starts
  if (want & W_PAUSE) esp_cmd(W_PAUSE);
  if (want & W_VOL) esp_cmd(W_VOL);
  if (t == NJ_STREAM) {
    if (!net_job_r) {
      stream_rec = net_job_rec;
      memcpy(stream_id, net_job_id, sizeof stream_id);
      stream_f = frames();
    } else if (net_job_r != 0xFA) stream_rec = 0xFFFF;   // stream may hold a part
  } else if (t == NJ_COVER && net_job_r && net_job_rec == prec
             && !memcmp(track_at(prec)->id, net_job_id, sizeof net_job_id)) {
    big_of = prec;                       // no cover: the placeholder, not tried again
    big_ok = 0;
  }
  if (net_job_type() || switch_wait || prec == 0xFFFF) return;
  if (pstate == P_RESOLVE) {
    if (stream_for(prec)) {
      src_ahead = !(t == NJ_STREAM && net_job_rec == prec);   // not the fetch just made for it
      psrc = 0;
      try_source();
    }
    else if (t == NJ_STREAM && net_job_rec == prec && net_job_r && net_job_r != 0xFA) {
      pfail = net_job_r;                 // this track's own fetch failed
      pstate = P_FAIL;
    } else if ((pfail = net_job_start(NJ_STREAM, prec)) != 0) pstate = P_FAIL;
    return;
  }
  if (pstate != P_PLAY && pstate != P_FAIL) return;
  if (big_of != prec && net_cover_state(prec, 1) == COV_NET) {
    if (net_job_start(NJ_COVER, prec)) { big_of = prec; big_ok = 0; }
    return;
  }
  // ahead: once, after some sound, not near the end
  if (pstate != P_PLAY || pre_stage > 1 || !has_next() || frames() - play_f < PRE_AFTER) return;
  n = track_at(prec)->duration;
  if (n && elapsed() + 20 > n) return;
  n = prec + 1;
  if (pre_stage++ == 0) { if (!stream_for(n)) net_job_start(NJ_STREAM, n); }
  else if (net_cover_state(n, 1) == COV_NET) net_job_start(NJ_COVER, n);
}
#endif

static void video_assets(void)
{
  font_load(FONT_XS, PG_FONT16, FONT_ADDR);
  font_load(FONT_S, PG_FONT20, FONT_ADDR + 0x10000UL);
  font_load(FONT_L, PG_FONT28, FONT_ADDR + 0x24000UL);
  font_load(FONT_T, PG_FONT14, FONT14_ADDR);
  dlc_reset();
  forget_covers(); big_ok = 0;
}

void ui_main(void) BANKED
{
  uint16_t k;
  uint8_t restored;
  uint32_t seen, polled = 0;
#ifdef FULL_FT_TEST
  uint8_t full_ft_started = 0;
#endif
  TS_BORDER = 0;
  kbd_init();
  forget_covers();
  if (!ft_init(FT_640X480_60)) {
    TS_BORDER = 2;               // no FT812: red border, stay on the Spectrum screen
    for (;;) __asm__("halt");
  }
  video_init();
  video_assets();
  TS_VCONFIG = VID_FT;
  __asm__("ei");
  state = ST_LOADING;
  wait_draw();
#ifdef TEST_JSON
  wifi_cfg_read();
  if (zf_detect(&esp)) {
#ifdef FULL_FT_TEST
    full_ft_stage = 1;
    full_ft_result = zf_asset_init();
    if (!full_ft_result) {
      full_ft_stage = 2;
      full_ft_result = zf_asset_test_pages(0x72, 14423UL);
      full_ft_stage = 3;
    }
#else
    (void)zf_asset_init();
#endif
  }
  state = ST_OK;
  show(L_TREND);
#else
  if (!zf_detect(&esp)) state = ST_NOESP;
  else {
    // Probe the optional service: development firmware can provide it while
    // retaining an older product version. Failure leaves the Z80 fallback.
    (void)zf_asset_init();
    connect();
    if (state == ST_OK) show(L_TREND);
  }
#endif
  seen = frames();
#ifdef FT_FIFO_REPAIR
  video_fifo_ready = 1;          // before this point faults must preserve startup evidence
#endif
  for (;;) {
#ifdef AUDIO_BUS_DIAG
    video_audio = au.state; video_track = prec; video_cover = big_ok;
#endif
#ifdef FT_FIFO_REPAIR
    if (video_fifo_state == 1) {
#ifdef FT_FIFO_LOOP
      (void)video_remote();     // P/S/R stay responsive during retry backoff
#endif
      if (video_fifo_begin()) {
        // Coprocessor-only reset preserves the JPEG/fonts in RAM_G. Rebuild
        // every UI cache fragment and font handle from a fresh CMD_DLSTART.
        dlc_reset();
        draw();
        if (video_fifo_finish(draw_ok)) {
          video_fault = 0;
          seen = frames(); polled = seen; vis_f = seen;
          TS_BORDER = 0;
        }
      }
      continue;
    }
#endif
    if (video_bus_hold()) {
#ifdef AUDIO_BUS_DIAG
      (void)video_remote();
#endif
      continue;
    }
#ifdef AUDIO_BUS_DIAG
    k = video_remote();
    if (video_hold) continue;
    if (k == 'A' && state == ST_OK && track_count) key(K_ENTER);
    if (k == 'N' && has_next()) switch_to(prec + 1);
    if (k == 'J' && prec != 0xFFFF) { big_of = 0xFFFF; big_ok = 0; }
#endif
    if (!video_fault) video_fault = video_check();
    if (video_fault) {
      restored = video_restore(video_fault);
      if (!restored) { TS_BORDER = 2; continue; }
      if (restored == VIDEO_RESTORED) {
        video_assets();
        draw();
        if (!video_ui_ready(draw_ok)) { video_fault = VIDEO_CONTENT; TS_BORDER = 2; continue; }
        TS_BORDER = 0; TS_VCONFIG = VID_FT;
      }
      video_fault = 0;
      seen = frames(); polled = seen; vis_f = seen;
#ifdef FULL_FT_TEST
      if (full_ft_injected) full_ft_recovered = 1;
#endif
    }
#ifdef FULL_FT_TEST
    if (!full_ft_started && track_count) {
      full_ft_started = 1; play(0); screen = SCR_PLAYING; idle = 0;
    }
#endif
    while ((k = kbd_get()) != K_NONE) key(k);
    if (video_fault) continue;     // F5 / a failure inside a key handler: recover before other jobs
    if (seek_wait && !--seek_wait) do_seek();
#ifdef TEST_JSON
    if (switch_wait && !--switch_wait) play_net();
#else
    if (switch_wait) switch_wait--;
    net_sched();
#endif
    // the next page when the cursor is on the last track
    if (state == ST_OK && is_list() && track_count && cursor + 1 == track_count && more_of[list_cur]
        && screen == SCR_BROWSE)
      fetch_list(list_cur, 1);
    if (idle < 0xFFFF) idle++;
    cover_job();
    if (frames() - polled >= 16) { polled = frames(); poll_player(); }   // also after a slow job
    if (vol_shown) vol_shown--;
    vis_job();
    if (ft_idle()) {
      dbg_dl = ft_rd16(FT_REG_CMD_DL);
      if (dbg_dl > dbg_dl_max) dbg_dl_max = dbg_dl;
      dbg_draws++;
      draw();
    }
#ifdef FT_FIFO_REPAIR
    if (video_fifo_state) continue; // unwind to repair before more SPI/UI scheduling
#endif
    ft_busy();
#ifdef FULL_FT_TEST
    // Test build only: lose the actual FT pixel clock after normal JPEG/UI work.
    // The full emulator test requires a fresh JPEG handoff after this recovery.
    if (full_ft_started && dbg_draws >= 10 && !full_ft_injected) {
      full_ft_injected = 1;
      ft_wr8(FT_REG_PCLK, 0);
    }
#endif
    if (!ft_wait_frame(seen)) video_fault = VIDEO_STALLED;
    seen = frames();
  }
}
