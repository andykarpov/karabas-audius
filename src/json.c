#include <string.h>
#include "json.h"

enum { S_WS, S_STR, S_ESC, S_HEX, S_BARE, S_SKIP };

js_t js;

static js_cb cb;
static js_want want;
static uint8_t st, want_key, in_key, ucount;
static uint16_t u, hi;              // \u code unit being read, a high surrogate waiting
static char *dst;                   // the string being read goes here (a key slot or val)
static uint8_t dmax;                // at most this many bytes

static char *long_buf;              // js_long
static uint16_t long_max;
uint16_t js_long_len;
uint8_t js_long_cut;
static uint8_t long_next, long_mode;   // the next string value / this one goes to long_buf

void js_long(char *buf, uint16_t max)
{
  long_buf = buf;
  long_max = max;
}

static void long_put(uint8_t c)
{
  if (js_long_len < long_max) long_buf[js_long_len++] = (char)c;
  else js_long_cut = 1;
}

// the plain bytes of a string: js_run (jsrun.s on the Z80) copies them to js_rdst while js_rroom
// lasts (skip mode when it is 0 at the call) and stops before '"' or '\\' or a byte with no room
char *js_rdst;
uint8_t js_rroom;
uint16_t js_run(const uint8_t *p, uint16_t n);

// skipping a value whole: js_skip (jsrun.s on the Z80) takes bytes until the value is over; the
// state lasts across pieces. sk_done = 1 when it is over (the byte after it is not taken when it is
// the delimiter of the parent: , } ]).
uint8_t sk_depth, sk_str, sk_esc, sk_done;
uint16_t js_skip(const uint8_t *p, uint16_t n);

#ifndef __SDCC
uint16_t js_skip(const uint8_t *p, uint16_t n)
{
  uint16_t k = 0;
  uint8_t c;
  while (k < n) {
    c = p[k];
    if (sk_str) {
      k++;
      if (sk_esc) sk_esc = 0;
      else if (c == '\\') sk_esc = 1;
      else if (c == '"') { sk_str = 0; if (!sk_depth) { sk_done = 1; return k; } }
      continue;
    }
    if (c == '"') sk_str = 1;
    else if (c == '{' || c == '[') sk_depth++;
    else if (c == '}' || c == ']') {
      if (!sk_depth) { sk_done = 1; return k; }       // the parent closes: a bare value ended
      if (!--sk_depth) { sk_done = 1; return k + 1; }
    } else if (c == ',' && !sk_depth) { sk_done = 1; return k; }
    k++;
  }
  return k;
}

uint16_t js_run(const uint8_t *p, uint16_t n)
{
  uint16_t k = 0;
  uint8_t copy = js_rroom != 0;
  for (; k < n; k++) {
    uint8_t c = p[k];
    if (c == '"' || c == '\\') break;
    if (copy) {
      if (!js_rroom) break;
      *js_rdst++ = (char)c;
      js_rroom--;
    }
  }
  return k;
}
#endif

void js_init(js_cb f, js_want w)
{
  memset(&js, 0, sizeof js);
  cb = f;
  want = w;
  st = S_WS;
  want_key = in_key = 0;
  long_next = long_mode = 0;
}

// a byte that does not fit: the value is cut; if the byte continues a character, that character's
// head is dropped too (the value ends where a character starts)
static void overflow(uint8_t c)
{
  uint8_t n = js.vlen;
  js.cut = 1;
  if ((c & 0xC0) == 0x80) {
    while (n && ((uint8_t)dst[n - 1] & 0xC0) == 0x80) n--;
    if (n && ((uint8_t)dst[n - 1] & 0xC0) == 0xC0) n--;
    js.vlen = n;
  }
}

static void put_byte(uint8_t c)
{
  if (js.cut) return;
  if (js.vlen < dmax) dst[js.vlen++] = (char)c;
  else overflow(c);
}

static void put_cp(uint32_t c)
{
  uint8_t b[4], n, i;
  if (c < 0x80) { b[0] = (uint8_t)c; n = 1; }
  else if (c < 0x800) { b[0] = 0xC0 | (uint8_t)(c >> 6); b[1] = 0x80 | (c & 0x3F); n = 2; }
  else if (c < 0x10000) { b[0] = 0xE0 | (uint8_t)(c >> 12); b[1] = 0x80 | ((c >> 6) & 0x3F);
                          b[2] = 0x80 | (c & 0x3F); n = 3; }
  else { b[0] = 0xF0 | (uint8_t)(c >> 18); b[1] = 0x80 | ((c >> 12) & 0x3F);
         b[2] = 0x80 | ((c >> 6) & 0x3F); b[3] = 0x80 | (c & 0x3F); n = 4; }
  if (js.cut) return;
  if (n > dmax - js.vlen) { js.cut = 1; return; }   // whole characters only
  for (i = 0; i < n; i++) dst[js.vlen++] = (char)b[i];
}

static void open_c(uint8_t arr)
{
  if (js.depth == JS_DEPTH) { js.err = 1; return; }
  js.depth++;
  js.arr[js.depth] = arr;
  cb(arr ? JS_ARR_START : JS_OBJ_START);
  want_key = !arr;
}

static void close_c(uint8_t arr)
{
  if (!js.depth || js.arr[js.depth] != arr) { js.err = 1; return; }
  cb(arr ? JS_ARR_END : JS_OBJ_END);
  js.depth--;
  want_key = 0;
}

static void bare_done(void)
{
  char *v = js.val;
  v[js.vlen] = 0;
  if (v[0] == 't' && !strcmp(v, "true")) cb(JS_TRUE);
  else if (v[0] == 'f' && !strcmp(v, "false")) cb(JS_FALSE);
  else if (v[0] == 'n' && !strcmp(v, "null")) cb(JS_NULL);
  else cb(JS_NUMBER);
}

// a value starts at this level: an array item has no key
static void value_starts(void)
{
  if (js.arr[js.depth]) js.key[js.depth + 1][0] = 0;
  js.vlen = 0;
  js.cut = 0;
}

static uint8_t hexv(uint8_t c)
{
  if (c >= '0' && c <= '9') return c - '0';
  c |= 0x20;
  if (c >= 'a' && c <= 'f') return c - 'a' + 10;
  return 0xFF;
}

// the input of js_feed: statics, so the small state functions below need no stack frame (SDCC)
static const uint8_t *fp;
static uint16_t fn;

static void take(uint16_t k)
{
  fp += k;
  fn -= k;
}

static void f_str_long(void)
{
  uint8_t c;
  uint16_t room = long_max - js_long_len;
  js_rdst = long_buf + js_long_len;
  js_rroom = room > 255 ? 255 : (uint8_t)room;     // 0: skip mode (the rest is cut)
  if (!room) js_long_cut = 1;
  take(js_run(fp, fn));
  if (room) js_long_len = (uint16_t)(js_rdst - long_buf);
  if (!fn) return;
  c = *fp;
  if (c != '"' && c != '\\') return;   // the piece of 255 is full: on with the next
  take(1);
  if (c == '\\') { st = S_ESC; return; }
  long_buf[js_long_len] = 0;
  long_mode = 0;
  st = S_WS;
  cb(JS_LONG);
}

static void f_str(void)
{
  uint8_t c;
  if (long_mode) { f_str_long(); return; }
  if (!js.cut) {
    c = *fp;
    if (js.vlen == dmax && c != '"' && c != '\\') { overflow(c); take(1); return; }   // no room
    js_rdst = dst + js.vlen;
    js_rroom = dmax - js.vlen;
  } else js_rroom = 0;
  take(js_run(fp, fn));
  if (!js.cut) js.vlen = (uint8_t)(js_rdst - dst);
  if (!fn) return;
  c = *fp;
  if (c != '"' && c != '\\') return;   // no room for c: the next turn cuts the value
  take(1);
  if (c == '\\') { st = S_ESC; return; }
  dst[js.vlen] = 0;
  st = S_WS;
  if (in_key) {
    in_key = 0;
    want_key = 0;
    if (want) {
      uint8_t w = want();
      if (!w) { sk_depth = sk_str = sk_esc = sk_done = 0; st = S_SKIP; }
      long_next = w == 2;
    }
  } else cb(JS_STRING);
}

static void f_skip(void)
{
  take(js_skip(fp, fn));
  if (sk_done) st = S_WS;
}

static void f_bare(void)
{
  uint8_t c = *fp;
  if (c > ' ' && c != ',' && c != ']' && c != '}' && c != ':' && c != '"' && c != '[' && c != '{') {
    if (js.vlen < JS_VAL_MAX - 1) js.val[js.vlen++] = (char)c;
    take(1);
    return;
  }
  bare_done();
  st = S_WS;                          // the delimiter again, in S_WS
}

static void f_ws(void)
{
  uint8_t c = *fp;
  take(1);
  if (c <= ' ') return;
  if (c == '"') {
    in_key = want_key && js.depth < JS_DEPTH;
    if (in_key) {
      dst = js.key[js.depth + 1];
      dmax = JS_KEY_MAX - 1;
      js.vlen = 0;
      js.cut = 0;
    } else {
      value_starts();
      dst = js.val;
      dmax = (uint8_t)(JS_VAL_MAX - 1);
      if (long_next) { long_mode = 1; js_long_len = 0; js_long_cut = 0; long_buf[0] = 0; }
    }
    long_next = 0;
    hi = 0;
    st = S_STR;
  } else if (c == ',') want_key = js.depth && !js.arr[js.depth];
  else if (c == ':') want_key = 0;
  else if (c == '{') { long_next = 0; value_starts(); open_c(0); }
  else if (c == '[') { long_next = 0; value_starts(); open_c(1); }
  else if (c == '}') close_c(0);
  else if (c == ']') close_c(1);
  else {
    long_next = 0;
    value_starts();
    js.val[js.vlen++] = (char)c;
    st = S_BARE;
  }
}

static void f_esc(void)
{
  uint8_t c = *fp;
  take(1);
  st = S_STR;
  switch (c) {
  case 'n': c = '\n'; break;
  case 't': c = '\t'; break;
  case 'r': c = '\r'; break;
  case 'b': c = '\b'; break;
  case 'f': c = '\f'; break;
  case 'u': st = S_HEX; u = 0; ucount = 0; return;
  default: break;                     // " \\ / and anything else: the character itself
  }
  if (long_mode) long_put(c);
  else put_byte(c);
}

static void f_hex(void)
{
  uint8_t h = hexv(*fp);
  take(1);
  if (h == 0xFF) { js.err = 1; st = S_STR; return; }
  u = (u << 4) | h;
  if (++ucount < 4) return;
  st = S_STR;
  if (u >= 0xD800 && u < 0xDC00) { hi = u; return; }   // wait for the low half
  if (long_mode) { long_put(u < 0x80 ? (uint8_t)u : '?'); hi = 0; return; }   // URLs: ASCII
  if (u >= 0xDC00 && u < 0xE000) {
    if (!hi) { js.err = 1; return; }
    put_cp(0x10000UL + ((uint32_t)(hi - 0xD800) << 10) + (u - 0xDC00));
  } else put_cp(u);
  hi = 0;
}

void js_feed(const uint8_t *p, uint16_t n)
{
  fp = p;
  fn = n;
  while (fn) {
    switch (st) {
    case S_STR: f_str(); break;
    case S_SKIP: f_skip(); break;
    case S_WS: f_ws(); break;
    case S_BARE: f_bare(); break;
    case S_ESC: f_esc(); break;
    case S_HEX: f_hex(); break;
    }
  }
}

void js_end(void)
{
  if (st == S_BARE) { bare_done(); st = S_WS; }
}
