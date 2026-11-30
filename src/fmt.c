#include "fmt.h"

char *fmt_str(char *d, const char *s)
{
  while ((*d = *s++)) d++;
  return d;
}

char *fmt_u32(char *d, uint32_t v)
{
  char t[10];
  uint8_t n = 0;
  do { t[n++] = '0' + (uint8_t)(v % 10); v /= 10; } while (v);
  while (n) *d++ = t[--n];
  *d = 0;
  return d;
}

char *fmt_hex8(char *d, uint8_t v)
{
  *d++ = "0123456789ABCDEF"[v >> 4];
  *d++ = "0123456789ABCDEF"[v & 15];
  *d = 0;
  return d;
}

char *fmt_hex16(char *d, uint16_t v)
{
  int8_t s;
  for (s = 12; s >= 0; s -= 4) *d++ = "0123456789ABCDEF"[(v >> s) & 15];
  *d = 0;
  return d;
}

static char *two(char *d, uint8_t v)
{
  *d++ = '0' + v / 10;
  *d++ = '0' + v % 10;
  *d = 0;
  return d;
}

char *fmt_mss(char *d, uint16_t sec)
{
  uint16_t m = sec / 60;
  if (m >= 60) {
    d = fmt_u32(d, m / 60);
    *d++ = ':';
    d = two(d, (uint8_t)(m % 60));
  } else d = fmt_u32(d, m);
  *d++ = ':';
  return two(d, (uint8_t)(sec % 60));
}

char *fmt_ascii(char *d, const char *s, uint8_t max)
{
  uint8_t n = 0, c;
  while ((c = (uint8_t)*s++)) {
    if ((c & 0xC0) == 0x80) continue;          // the rest of a character
    if (n == max) { d = fmt_str(d, "..."); break; }
    *d++ = c < 0x80 && c >= 0x20 ? (char)c : '?';
    n++;
  }
  *d = 0;
  return d;
}

// a code page string (tools/codepage.py) -> UTF-8, percent-encoded for a URL query
char *fmt_urlenc(char *d, const char *s)
{
  static const char hex[] = "0123456789ABCDEF";
  uint8_t c, b[2], n, i;
  uint16_t u;
  while ((c = (uint8_t)*s++) != 0) {
    if (c < 0x80) u = c;
    else if (c < 0xB0) u = 0x410 + (c - 0x80);          // А..Я а..п
    else if (c >= 0xE0 && c < 0xF0) u = 0x440 + (c - 0xE0);   // р..я
    else if (c == 0xF0) u = 0x401;                        // Ё
    else if (c == 0xF1) u = 0x451;                        // ё
    else continue;
    if (u < 0x80) { b[0] = (uint8_t)u; n = 1; }
    else { b[0] = 0xC0 | (uint8_t)(u >> 6); b[1] = 0x80 | (u & 0x3F); n = 2; }
    for (i = 0; i < n; i++) {
      c = b[i];
      if ((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') ||
          c == '-' || c == '_' || c == '.' || c == '~') *d++ = (char)c;
      else { *d++ = '%'; *d++ = hex[c >> 4]; *d++ = hex[c & 15]; }
    }
  }
  *d = 0;
  return d;
}

