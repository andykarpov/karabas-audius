#include <string.h>
#include "ts.h"
#include "net.h"
#include "zifi32.h"
#include "ft.h"

fetch_t fetch;
uint16_t track_count;

#define PIECE 0x4000

static uint8_t json_page;          // the page of the piece being parsed
static uint8_t only_stream, got_one;   // net_stream: no records, the stream of the track

// the parser calls this with window 3 = the JSON piece; the record goes to its page and the
// JSON page comes back before the parser goes on
static void got(const track_t *t)
{
  if (only_stream) { got_one = 1; return; }
  if (track_count >= TRACKS_MAX) return;
  memcpy(track_at(track_count), t, sizeof(track_t));
  track_count++;
  PAGE3(json_page);
}

// ---- the stream of one track: /tracks?id=ID (the same "data" array) parsed for stream.url and
// stream.mirrors; the list is not touched
static char src[sizeof stream.url + 48];

uint8_t net_stream(const char *id) BANKED
{
  char *p;
  uint8_t r;
  strcpy(src, API_BASE "/tracks?id=");
  p = src + strlen(src);
  strcpy(p, id);
  strcat(p, "&" APP_NAME_Q);
  only_stream = 1;
  got_one = 0;
  stream.url[0] = 0;
  stream.mirrors = 0;
  tracks_stream(1);
  r = net_fetch(src);
  tracks_stream(0);
  only_stream = 0;
  if (r) return r;
  return got_one && stream.url[0] && !stream.cut ? 0 : 0xFF;
}

// source k: 0 = stream.url, 1.. = a mirror host with the path and query of stream.url; NULL: none
const char *net_source(uint8_t k) BANKED
{
  const char *path;
  uint8_t slashes = 0;
  if (!k) return stream.url;
  if (k > stream.mirrors) return 0;
  for (path = stream.url; *path; path++)          // the path starts at the third '/'
    if (*path == '/' && ++slashes == 3) break;
  if (!*path) return 0;
  strcpy(src, stream.mirror[k - 1]);
  strcat(src, path);
  return src;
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
  if (!only_stream) track_count = 0;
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
    ft_busy();
    off += n;
  }
  fetch.count = tracks_end();
  if (!fetch.err && tracks_error()) { fetch.err = 1; fetch.step = 3; }
  zf_delete_obj(h);
  return fetch.err;
}
#endif

// ---- covers: the JPEG in the pages PG_COVER.. (or, in emujson, the test covers of the SPG) into
// RAM_G at addr by CMD_LOADIMAGE (RGB565); 0 = ok

// the JPEG of size bytes in the pages from pg (the first byte at off0 of pg) to the coprocessor
static uint8_t loadimage(uint8_t pg, uint16_t off0, uint32_t size, uint32_t addr)
{
  uint32_t left = size;
  uint16_t n, k;
  uint8_t *p;
  ft_c(CMD_DLSTART);
  ft_cmd(CMD_LOADIMAGE);
  ft_c(addr);
  ft_c(0);
  while (left) {
    PAGE3(pg);
    n = PIECE - off0;
    if (n > left) n = (uint16_t)left;
    p = WIN3 + off0;
    for (k = 0; k < n; k += 4) ft_c(*(uint32_t *)(p + k));   // the tail word: bytes past the end
    left -= n;
    pg++;
    off0 = 0;
  }
  ft_flush();
  for (k = 0; k < 60000 && !ft_idle(); k++)
    ;
  return ft_idle() ? 0 : 0xFD;
}

#ifdef TEST_JSON
// the covers of make emujson COVERS=...: tools/mkpages.py (4 bytes of size, then the file) in
// pages #70 (150x150) and #72 (480x480); every track gets them
uint8_t net_cover(uint16_t i, uint32_t addr, uint8_t big) BANKED
{
  uint8_t pg = big ? 0x72 : 0x70;
  uint32_t size;
  (void)i;
  PAGE3(pg);
  size = *(uint32_t *)WIN3;
  if (!size || size > 0x10000UL) return 0xFF;
  return loadimage(pg, 4, size, addr);
}
#else
static char url[sizeof(((track_t *)0)->art)];

uint8_t net_cover(uint16_t i, uint32_t addr, uint8_t big) BANKED
{
  uint8_t h, r = 0, pg;
  uint32_t size, off;
  uint16_t n;
  char *q;
  track_t *t = track_at(i);
  if (!(t->flags & TF_ART)) return 0xFF;
  memcpy(url, t->art, sizeof url);
  if (big && (q = strstr(url, "150x150"))) { q[0] = '4'; q[1] = '8'; q[2] = '0'; q[4] = '4'; q[5] = '8'; q[6] = '0'; }
  if ((r = zf_http_get(url, &h, &size))) return r;
  if (size > (uint32_t)COVER_PAGES * PIECE) { zf_delete_obj(h); return 0xFE; }
  for (off = 0, pg = 0; off < size; off += n, pg++) {
    n = size - off > PIECE ? PIECE : (uint16_t)(size - off);
    PAGE3(PG_COVER + pg);
    if ((r = zf_read_obj(h, off, WIN3, n))) break;
  }
  zf_delete_obj(h);
  if (r) return r;
  return loadimage(PG_COVER, 0, size, addr);
}
#endif
