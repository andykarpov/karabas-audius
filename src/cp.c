#include "cp.h"
#include "cp_table.h"

static uint8_t lookup(uint16_t u)
{
  uint8_t lo = 0, hi = CP_TABLE_N, mid;
  while (lo < hi) {
    mid = (lo + hi) >> 1;
    if (cp_uni[mid] < u) lo = mid + 1;
    else hi = mid;
  }
  return lo < CP_TABLE_N && cp_uni[lo] == u ? cp_code[lo] : 0;
}

// pictographs and their helpers: dropped (titles are full of them)
static uint8_t dropped(uint32_t u)
{
  return u >= 0x1F000 || (u >= 0x2600 && u <= 0x27BF) ||
         u == 0xFE0F || u == 0xFE0E || u == 0x200D || u == 0x200B || (u >= 0xE000 && u <= 0xF8FF) ||
         (u >= 0x2B00 && u <= 0x2BFF) || (u >= 0x1F1E6 && u <= 0x1F1FF);
}

uint8_t cp_from_utf8(char *d, const char *s, uint8_t max)
{
  uint8_t n = 0, c, k, out;
  uint32_t u;
  while ((c = (uint8_t)*s) && n < max) {
    s++;
    if (c < 0x80) u = c;
    else {
      if (c >= 0xF0) { u = c & 0x07; k = 3; }
      else if (c >= 0xE0) { u = c & 0x0F; k = 2; }
      else if (c >= 0xC0) { u = c & 0x1F; k = 1; }
      else continue;                       // a stray continuation byte
      while (k && ((uint8_t)*s & 0xC0) == 0x80) { u = (u << 6) | ((uint8_t)*s++ & 0x3F); k--; }
      if (k) { u = '?'; }                  // cut short
    }
    if (u < 0x20 || u == 0x7F || u == 0xA0) out = ' ';
    else if (u < 0x80) out = (uint8_t)u;
    else if (dropped(u)) continue;
    else if (u < 0x10000 && (out = lookup((uint16_t)u))) ;
    else out = '?';
    if (out == ' ' && (!n || d[n - 1] == ' ')) continue;   // no leading or double spaces
    d[n++] = (char)out;
  }
  while (n && d[n - 1] == ' ') n--;
  d[n] = 0;
  return n;
}
