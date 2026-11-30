// The fields of a track in the "data" array of /v1/tracks/... (Ф0 of docs/PLAN.md):
//   depth 1 the root object, 2 the "data" array, 3 a track, 4 its user / artwork / access objects.
#include <string.h>
#include "audius.h"

static track_t cur;
static track_cb got_cb;
static uint16_t count;
static uint8_t in_data, stream_ok, streamable, gone;
static uint8_t stream_on;
stream_t stream;
art_mirrors_t art_mirrors;

void tracks_stream(uint8_t on) { stream_on = on; }

static void copy(char *d, uint8_t size, const char *s)
{
  uint8_t n = (uint8_t)strlen(s);
  if (n > size - 1) {
    n = size - 1;
    while (n && ((uint8_t)s[n] & 0xC0) == 0x80) n--;   // keep whole characters
  }
  memcpy(d, s, n);
  d[n] = 0;
}

static uint32_t num(const char *s)
{
  uint32_t v = 0;
  while (*s >= '0' && *s <= '9') v = v * 10 + (*s++ - '0');
  return v;
}

// k is the key of the scalar; the first letter is tested first (the Z80 calls this for every field)
#define IS(k, lit) ((k)[0] == (lit)[0] && !strcmp((k), (lit)))

static void on_event(uint8_t ev)
{
  const char *k;
  uint8_t d = js.depth;
  if (d == 2) {
    if (js.arr[2] && IS(js.key[2], "data")) {
      if (ev == JS_ARR_START) in_data = 1;
      else if (ev == JS_ARR_END) in_data = 0;
    }
    return;
  }
  if (!in_data || d < 3) return;
  if (d == 5) {                               // stream / artwork.mirrors: arrays of "https://host"
    if (ev != JS_STRING || js.cut || !IS(js.key[5], "mirrors")) return;
    if (js.key[4][0] == 's') {
      if (stream_on && stream.mirrors < MIRRORS && js.vlen < sizeof stream.mirror[0])
        copy(stream.mirror[stream.mirrors++], sizeof stream.mirror[0], js.val);
    } else if (IS(js.key[4], "artwork") && art_mirrors.n < MIRRORS && js.vlen < sizeof art_mirrors.host[0])
      copy(art_mirrors.host[art_mirrors.n++], sizeof art_mirrors.host[0], js.val);
    return;
  }
  if (d > 4) return;
  if (ev < JS_STRING) {                       // containers: only a track starts or ends
    if (d != 3 || js.arr[3]) return;
    if (ev == JS_OBJ_START) {
      memset(&cur, 0, sizeof(cur));
      stream_ok = streamable = gone = 0;
      art_mirrors.n = 0;
      if (stream_on) { stream.url[0] = 0; stream.mirrors = 0; stream.cut = 0; }
    } else if (ev == JS_OBJ_END) {
      if (stream_ok && streamable && !gone && cur.id[0]) {
        cur.flags |= TF_STREAM;
        count++;
        got_cb(&cur);
      }
    }
    return;
  }
  if (d == 3) {                               // a field of the track
    k = js.key[4];
    switch (k[0]) {
    case 'i':
      if (IS(k, "id")) { if (ev == JS_STRING) copy(cur.id, sizeof cur.id, js.val); }
      else if (IS(k, "is_streamable")) streamable = ev == JS_TRUE;
      else if (IS(k, "is_delete")) gone |= ev == JS_TRUE;
      else if (IS(k, "is_available")) gone |= ev == JS_FALSE;
      break;
    case 't':
      if (IS(k, "title") && ev == JS_STRING) copy(cur.title, sizeof cur.title, js.val);
      break;
    case 'g':
      if (IS(k, "genre") && ev == JS_STRING) copy(cur.genre, sizeof cur.genre, js.val);
      break;
    case 'd':
      if (IS(k, "duration") && ev == JS_NUMBER) cur.duration = (uint16_t)num(js.val);
      break;
    case 'p':
      if (IS(k, "play_count") && ev == JS_NUMBER) cur.plays = num(js.val);
      break;
    }
    return;
  }
  k = js.key[5];                              // depth 4: user / artwork / access
  switch (js.key[4][0]) {
  case 'u':
    if (IS(js.key[4], "user") && ev == JS_STRING) {
      if (IS(k, "name")) copy(cur.artist, sizeof cur.artist, js.val);
      else if (IS(k, "handle")) copy(cur.handle, sizeof cur.handle, js.val);
      else if (IS(k, "id")) copy(cur.user_id, sizeof cur.user_id, js.val);
    }
    break;
  case 's':
    if (ev == JS_LONG && IS(js.key[4], "stream") && IS(k, "url")) stream.cut = js_long_cut;
    break;
  case 'a':
    if (IS(js.key[4], "artwork")) {
      if (IS(k, "150x150") && ev == JS_STRING && !js.cut && js.vlen < sizeof cur.art) {
        copy(cur.art, sizeof cur.art, js.val);
        cur.flags |= TF_ART;
      }
    } else if (IS(js.key[4], "access") && IS(k, "stream")) stream_ok = ev == JS_TRUE;
    break;
  }
}

// the keys whose values are wanted; the rest is skipped whole (most of a track: 90 keys, the user
// object alone ~2.8 KB)
static uint8_t want(void)
{
  uint8_t d = js.depth;
  const char *k = js.key[d + 1];
  if (d == 1) return IS(k, "data");
  if (!in_data) return 0;
  if (d == 3) {
    switch (k[0]) {
    case 'i': return IS(k, "id") || IS(k, "is_streamable") || IS(k, "is_delete") || IS(k, "is_available");
    case 't': return IS(k, "title");
    case 'g': return IS(k, "genre");
    case 'd': return IS(k, "duration");
    case 'p': return IS(k, "play_count");
    case 'u': return IS(k, "user");
    case 'a': return IS(k, "artwork") || IS(k, "access");
    case 's': return stream_on && IS(k, "stream");
    }
    return 0;
  }
  if (d == 4) {
    const char *o = js.key[4];
    if (o[0] == 'u') return IS(k, "name") || IS(k, "handle") || IS(k, "id");
    if (o[0] == 'a' && o[1] == 'r') return IS(k, "150x150") || IS(k, "mirrors");
    if (o[0] == 'a') return IS(k, "stream");
    if (o[0] == 's') return IS(k, "url") ? 2 : IS(k, "mirrors");
  }
  return 0;
}

void tracks_begin(track_cb got)
{
  got_cb = got;
  count = 0;
  in_data = 0;
  js_init(on_event, want);
  js_long(stream.url, sizeof stream.url - 1);
}

void tracks_feed(const uint8_t *p, uint16_t n)
{
  js_feed(p, n);
}

uint16_t tracks_end(void)
{
  js_end();
  return count;
}

uint8_t tracks_error(void)
{
  return js.err || js.depth;
}
