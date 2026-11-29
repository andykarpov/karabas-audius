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

char *fmt_hex16(char *d, uint16_t v)
{
  int8_t s;
  for (s = 12; s >= 0; s -= 4) *d++ = "0123456789ABCDEF"[(v >> s) & 15];
  *d = 0;
  return d;
}
