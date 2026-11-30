// Small number formatting (no printf: it takes ~3 KB of the common code). Each returns the end of
// the text it wrote (its 0 is written too), so calls can be chained.
#pragma once
#include <stdint.h>

char *fmt_str(char *d, const char *s);
char *fmt_u32(char *d, uint32_t v);
char *fmt_hex16(char *d, uint16_t v);
char *fmt_hex8(char *d, uint8_t v);
char *fmt_mss(char *d, uint16_t sec);               // m:ss (or h:mm:ss)
// UTF-8 -> ASCII for the ROM fonts of the FT812: every other character becomes '?'; at most max
// characters are written (then "...")
char *fmt_ascii(char *d, const char *s, uint8_t max);
// a code page string -> UTF-8, percent-encoded (the Cyrillic of the keyboard: А..я, Ё ё; other codes
// above #7F are dropped); returns the end
char *fmt_urlenc(char *d, const char *s);
