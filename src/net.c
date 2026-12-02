#include <string.h>
#include "ts.h"
#include "net.h"
#include "zifi32.h"
#include "ft.h"
#include "hosts.h"

fetch_t fetch;
uint8_t list_cur;
uint16_t list_n[LISTS];

#define PIECE 0x4000

static uint8_t json_page;          // the page of the piece being parsed
static uint8_t only_stream, got_one;   // net_stream: no records, the stream of the track

// the parser calls this with window 3 = the JSON piece; the hosts of the cover go to the host
// table, the record to its page, and the JSON page comes back before the parser goes on
static void got(const track_t *t)
{
  uint8_t h[ART_HOSTS], k;
  track_t *r;
  if (only_stream) { got_one = 1; return; }
  if (track_count >= TRACKS_MAX) return;
  memset(h, HOST_NONE, sizeof h);
  if (t->flags & TF_ART) {
    h[0] = host_add(t->art);
    for (k = 0; k < art_mirrors.n && k + 1 < ART_HOSTS; k++) h[k + 1] = host_add(art_mirrors.host[k]);
  }
  r = track_at(LIST_REC(list_cur, track_count));
  memcpy(r, t, sizeof(track_t));
  memcpy(r->art_host, h, sizeof h);
  track_count++;
  PAGE3(json_page);
}

// ---- the stream of one track: /tracks?id=ID (the same "data" array) parsed for stream.url and
// stream.mirrors; the list is not touched
static char src[sizeof stream.url + 48];
static uint8_t src_host[MIRRORS + 1];   // the host of each source (0 = stream.url, 1.. mirrors)
static uint8_t src_order[MIRRORS + 1];  // the sources in the order to try
static uint8_t src_n;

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
  r = net_fetch(src, 0);
  tracks_stream(0);
  only_stream = 0;
  if (r) return r;
  if (!got_one || !stream.url[0] || stream.cut) return 0xFF;
  // the order of the sources: hosts that answered first, those that failed last (a stream is
  // worth a slow try more than a cover)
  {
    uint8_t k, h[MIRRORS + 1], o[MIRRORS + 1], n;
    src_host[0] = host_add(stream.url);
    for (k = 0; k < stream.mirrors; k++) src_host[k + 1] = host_add(stream.mirror[k]);
    for (k = 0; k <= stream.mirrors; k++) h[k] = src_host[k];
    n = host_order(h, stream.mirrors + 1, o, 1);
    src_n = 0;
    for (r = 0; r < n; r++)                    // hosts -> sources
      for (k = 0; k <= stream.mirrors; k++)
        if (src_host[k] == o[r]) src_order[src_n++] = k;
    for (k = 0; k <= stream.mirrors; k++)      // a host not in the table: last
      if (src_host[k] == HOST_NONE) src_order[src_n++] = k;
  }
  return 0;
}

void net_source_result(uint8_t k, uint8_t ok) BANKED
{
  if (k < src_n) host_result(src_host[src_order[k]], ok ? HR_OK : HR_FAIL);
}

// the k-th source to try: stream.url or a mirror host with the path and query of stream.url
const char *net_source(uint8_t k) BANKED
{
  uint8_t p;
  if (k >= src_n) return 0;
  k = src_order[k];
  if (!k) return stream.url;
  if (!(p = url_path(stream.url))) return 0;
  strcpy(src, stream.mirror[k - 1]);
  strcat(src, stream.url + p);
  return src;
}

#ifdef TEST_JSON
// make emujson: the response is in the SPG (page #5F = its size, #60.. = the JSON, tools/mkjsonpages.py)
uint8_t net_fetch(const char *url, uint8_t more) BANKED
{
  uint32_t off = 0, size;
  uint16_t n;
  (void)url;
  memset(&fetch, 0, sizeof fetch);
  if (more) return 0;                      // one page in the test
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

uint8_t net_fetch(const char *url, uint8_t more) BANKED
{
  uint8_t h, r;
  uint32_t off = 0, size;
  uint16_t n;
  memset(&fetch, 0, sizeof fetch);
  if (!only_stream && !more) track_count = 0;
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

// ---- covers: the JPEGs are kept in pages (THUMB_SLOTS of one page for 150x150, BIG_SLOTS of
// BIG_PAGES for 480x480), the least recently used one is taken for a new cover. A slot starts with
// a header (the id of the track, the size), the JPEG follows. A cover not in a slot is fetched from
// the host of art, then the hosts of artwork.mirrors, in the order of host_order (hosts.c).

#define HDR 32
typedef struct {
  char id[16];
  uint32_t size;
} slot_hdr_t;

static uint16_t key[THUMB_SLOTS + BIG_SLOTS];   // a hash of the id, 0 = empty
static uint16_t used[THUMB_SLOTS + BIG_SLOTS];  // when last used
static uint16_t clock;
char cov_host[40];                              // the host of the last fetch (the debug line)
uint8_t cov_status;                             // the ESP status of it

static uint8_t slot_page(uint8_t s)
{
  return s < THUMB_SLOTS ? PG_THUMB + s : PG_BIG + (s - THUMB_SLOTS) * BIG_PAGES;
}

static uint16_t hash(const char *id)
{
  uint16_t h = 5381;
  while (*id) h = h * 33 + (uint8_t)*id++;
  return h | 1;
}

// the slot holding the cover of id, 0xFF none
static uint8_t find(const char *id, uint8_t big)
{
  uint8_t s = big ? THUMB_SLOTS : 0, e = big ? THUMB_SLOTS + BIG_SLOTS : THUMB_SLOTS;
  uint16_t h = hash(id);
  for (; s < e; s++)
    if (key[s] == h) {
      PAGE3(slot_page(s));
      if (!strcmp(((slot_hdr_t *)WIN3)->id, id)) return s;
    }
  return 0xFF;
}

static uint8_t lru(uint8_t big)
{
  uint8_t s = big ? THUMB_SLOTS : 0, e = big ? THUMB_SLOTS + BIG_SLOTS : THUMB_SLOTS, best = s;
  for (; s < e; s++) {
    if (!key[s]) return s;
    if ((uint16_t)(clock - used[s]) > (uint16_t)(clock - used[best])) best = s;
  }
  return best;
}

// byte i of the file in the pages from pg (the first byte at off0 of pg)
static uint8_t file_byte(uint8_t pg, uint16_t off0, uint32_t i)
{
  i += off0;
  PAGE3(pg + (uint8_t)(i >> 14));
  return WIN3[(uint16_t)i & (PIECE - 1)];
}

// 1: SOI at the start and EOI in the last 32 bytes. CMD_LOADIMAGE of a cut JPEG waits for the rest
// and takes the next commands as image data: the picture stops for good (the sound goes on)
static uint8_t jpeg_ok(uint8_t pg, uint16_t off0, uint32_t size)
{
  uint32_t i, end;
  if (size < 4 || file_byte(pg, off0, 0) != 0xFF || file_byte(pg, off0, 1) != 0xD8) return 0;
  end = size > 34 ? size - 32 : 2;
  for (i = size - 1; i > end; i--)
    if (file_byte(pg, off0, i) == 0xD9 && file_byte(pg, off0, i - 1) == 0xFF) return 1;
  return 0;
}

// the JPEG of size bytes in the pages from pg (the first byte at off0 of pg) to the coprocessor;
// 0xFC: not a whole JPEG, 0xFD: the coprocessor was reset (a fault, a stall)
static uint8_t loadimage(uint8_t pg, uint16_t off0, uint32_t size, uint32_t addr)
{
  uint32_t left = size;
  uint16_t n, k;
  uint8_t *p, faults = ft_faults;
  if (!jpeg_ok(pg, off0, size)) return 0xFC;
  ft_c(CMD_DLSTART);
  ft_cmd(CMD_LOADIMAGE);
  ft_c(addr);
  ft_c(0);
  while (left) {
    PAGE3(pg);
    n = PIECE - off0;
    if (n > left) n = (uint16_t)left;
    p = WIN3 + off0;
    for (k = 0; k < n; k += 4) {
      // the coprocessor was reset while the data went (a flush of a full list): the rest of the
      // JPEG would run as commands
      if (!(k & 0x3FF) && ft_faults != faults) { ft_drop(); return 0xFD; }
      ft_c(*(uint32_t *)(p + k));   // the tail word: bytes past the end
    }
    left -= n;
    pg++;
    off0 = 0;
  }
  if (ft_faults != faults) { ft_drop(); return 0xFD; }   // a reset at the last flush
  return ft_sync() && ft_faults == faults ? 0 : 0xFD;
}

static uint8_t from_slot(uint8_t s, uint32_t addr)
{
  uint32_t size;
  PAGE3(slot_page(s));
  size = ((slot_hdr_t *)WIN3)->size;
  used[s] = ++clock;
  if (!loadimage(slot_page(s), HDR, size, addr)) return 0;
  key[s] = 0;                      // not decoded: fetched again next time, not a freeze each time
  return 0xFD;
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

uint8_t net_cover_state(uint16_t i, uint8_t big) BANKED { (void)i; (void)big; return COV_CACHED; }
#else
// the URL and the path of art share src (free while no stream is being set up)
#define url  src
#define path (src + sizeof src - sizeof(((track_t *)0)->art))
static char id[16];
static uint8_t hosts[ART_HOSTS], flags;

// the fields of track i into RAM (its page is gone while slots are paged)
static void track_fields(uint16_t i)
{
  track_t *t = track_at(i);
  uint8_t p = url_path(t->art);
  memcpy(id, t->id, sizeof id);
  strcpy(path, t->art + p);
  memcpy(hosts, t->art_host, sizeof hosts);
  flags = t->flags;
  if (!p) flags &= ~TF_ART;
}

uint8_t net_cover_state(uint16_t i, uint8_t big) BANKED
{
  track_fields(i);
  if (!(flags & TF_ART) || (flags & (big ? TF_NOBIG : TF_NOART))) return COV_NONE;
  return find(id, big) != 0xFF ? COV_CACHED : COV_NET;
}

uint8_t net_cover(uint16_t i, uint32_t addr, uint8_t big) BANKED
{
  uint8_t h, r = 0xFF, s, pg, k, n, order[ART_HOSTS];
  uint32_t size, off, limit = big ? (uint32_t)BIG_PAGES * PIECE - HDR : PIECE - HDR;
  uint16_t len;
  char *q;
  track_fields(i);
  if (!(flags & TF_ART) || (flags & (big ? TF_NOBIG : TF_NOART))) return 0xFF;
  if ((s = find(id, big)) != 0xFF) return from_slot(s, addr);
  if (big && (q = strstr(path, "150x150"))) { q[0] = '4'; q[1] = '8'; q[2] = '0'; q[4] = '4'; q[5] = '8'; q[6] = '0'; }
  s = lru(big);
  key[s] = 0;
  n = host_order(hosts, ART_HOSTS, order, 0);
  for (k = 0; k < n; k++) {
    host_get(order[k], url);
    { uint8_t j = 0; const char *c = url + 8;          // without https://
      while (c[j] && j < sizeof cov_host - 1) { cov_host[j] = c[j]; j++; }
      cov_host[j] = 0; }
    strcat(url, path);
    r = zf_http_get(url, &h, &size);
    cov_status = zf_last_status();
    if (r) { host_result(order[k], cov_status == 0xB3 ? HR_MISSING : HR_FAIL); continue; }
    if (!size || size > limit) { zf_delete_obj(h); r = 0xFE; host_result(order[k], HR_OK); break; }
    for (off = 0, pg = slot_page(s); off < size; off += len, pg++) {
      uint16_t at = off ? 0 : HDR;
      len = PIECE - at;
      if (len > size - off) len = (uint16_t)(size - off);
      PAGE3(pg);
      if ((r = zf_read_obj(h, off, WIN3 + at, len))) break;
    }
    zf_delete_obj(h);
    if (!r && !jpeg_ok(slot_page(s), HDR, size)) {    // cut on the way: not cached, the host not blamed
      host_result(order[k], HR_OK);
      r = 0xFC;
      continue;
    }
    if (r) { host_result(order[k], HR_FAIL); continue; }
    host_result(order[k], HR_OK);
    PAGE3(slot_page(s));
    memcpy(((slot_hdr_t *)WIN3)->id, id, sizeof id);
    ((slot_hdr_t *)WIN3)->size = size;
    key[s] = hash(id);
    return from_slot(s, addr);
  }
  track_at(i)->flags |= big ? TF_NOBIG : TF_NOART;   // no host had it: not tried again
  return r;
}
#endif
