#include <string.h>
#include "ts.h"
#include "net.h"
#include "zifi32.h"
#include "ft.h"

fetch_t fetch;
uint16_t track_count;

#define PIECE 0x4000

static uint8_t json_page;          // the page of the piece being parsed

// the parser calls this with window 3 = the JSON piece; the record goes to its page and the
// JSON page comes back before the parser goes on
static void got(const track_t *t)
{
  if (track_count >= TRACKS_MAX) return;
  memcpy(track_at(track_count), t, sizeof(track_t));
  track_count++;
  PAGE3(json_page);
}

#ifdef TEST_JSON
// make emujson: the response is in the SPG (page #5F = its size, #60.. = the JSON, tools/mkjsonpages.py)
uint8_t net_fetch(const char *url) BANKED
{
  uint32_t off = 0, size;
  uint16_t n;
  (void)url;
  memset(&fetch, 0, sizeof fetch);
  track_count = 0;
  PAGE3(0x5F);
  size = *(uint32_t *)WIN3;
  fetch.bytes = size;
  tracks_begin(got);
  for (json_page = 0x60; off < size; json_page++, off += n) {
    n = size - off > PIECE ? PIECE : (uint16_t)(size - off);
    PAGE3(json_page);
    tracks_feed(WIN3, n);
  }
  fetch.count = tracks_end();
  if (tracks_error()) { fetch.err = 1; fetch.step = 3; }
  return fetch.err;
}
#else

uint8_t net_fetch(const char *url) BANKED
{
  uint8_t h, r;
  uint32_t off = 0, size;
  uint16_t n;
  memset(&fetch, 0, sizeof fetch);
  track_count = 0;
  if ((r = zf_http_get(url, &h, &size))) {
    fetch.err = r; fetch.step = 1; fetch.status = zf_last_status();
    return r;
  }
  fetch.bytes = size;
  tracks_begin(got);
  while (off < size) {
    n = size - off > PIECE ? PIECE : (uint16_t)(size - off);
    json_page = PG_JSON;
    PAGE3(PG_JSON);
    if ((r = zf_read_obj(h, off, WIN3, n))) {
      fetch.err = r; fetch.step = 2; fetch.status = zf_last_status();
      break;
    }
    tracks_feed(WIN3, n);
    off += n;
  }
  fetch.count = tracks_end();
  if (!fetch.err && tracks_error()) { fetch.err = 1; fetch.step = 3; }
  zf_delete_obj(h);
  return fetch.err;
}
#endif

// ---- a cover: GET of the 150x150 JPEG of track i into the pages PG_COVER.., then CMD_LOADIMAGE
// into RAM_G at addr (RGB565); 0 = ok
static char url[sizeof(((track_t *)0)->art)];

uint8_t net_cover(uint16_t i, uint32_t addr) BANKED
{
  uint8_t h, r = 0, pg;
  uint32_t size, off;
  uint16_t n, k, words;
  track_t *t = track_at(i);
  if (!(t->flags & TF_ART)) return 0xFF;
  memcpy(url, t->art, sizeof url);
  if ((r = zf_http_get(url, &h, &size))) return r;
  if (size > (uint32_t)COVER_PAGES * PIECE) { zf_delete_obj(h); return 0xFE; }
  for (off = 0, pg = 0; off < size; off += n, pg++) {
    n = size - off > PIECE ? PIECE : (uint16_t)(size - off);
    PAGE3(PG_COVER + pg);
    if ((r = zf_read_obj(h, off, WIN3, n))) break;
  }
  zf_delete_obj(h);
  if (r) return r;
  ft_c(CMD_DLSTART);
  ft_c(CMD_LOADIMAGE);
  ft_c(addr);
  ft_c(0);
  for (off = 0, pg = 0; off < size; off += PIECE, pg++) {
    n = size - off > PIECE ? PIECE : (uint16_t)(size - off);
    words = (n + 3) / 4;
    PAGE3(PG_COVER + pg);
    for (k = 0; k < words; k++) ft_c(((uint32_t *)WIN3)[k]);
  }
  ft_flush();
  for (k = 0; k < 60000 && !ft_idle(); k++)
    ;
  return ft_idle() ? 0 : 0xFD;
}
