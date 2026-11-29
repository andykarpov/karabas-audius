// UTF-8 -> the code page of the UI fonts (tools/codepage.py). Portable C (host test).
#pragma once
#include <stdint.h>

// at most max bytes (+ 0) into d: ASCII as is (control characters -> space), the characters of the
// code page as their codes, emoji, variation selectors and joiners dropped, anything else '?';
// runs of spaces become one. Returns the length.
uint8_t cp_from_utf8(char *d, const char *s, uint8_t max);
