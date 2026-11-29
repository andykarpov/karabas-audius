#include "check.h"
#include "../../src/cp.h"

int main(void)
{
  char b[64];
  cp_from_utf8(b, "Hello", 60); CHECK_STR(b, "Hello");
  cp_from_utf8(b, "\xD0\x9F\xD1\x80\xD0\xB8\xD0\xB2\xD1\x96\xD1\x82", 60);   // Привіт
  CHECK_STR(b, "\x8F\xE0\xA8\xA2\xF9\xE2");
  cp_from_utf8(b, "\xD0\x90\xD1\x8F\xD0\x81\xD1\x91\xD2\x90\xD2\x91", 60);   // А я Ё ё Ґ ґ
  CHECK_STR(b, "\x80\xEF\xF0\xF1\xF6\xF7");
  cp_from_utf8(b, "\xF0\x9F\x8E\xAE 8BIT \xF0\x9F\x94\xA5", 60);              // emoji dropped
  CHECK_STR(b, "8BIT");
  cp_from_utf8(b, "a\xE2\x80\x94" "b\xE2\x80\xA6", 60);                       // — …
  CHECK_STR(b, "a\xB1" "b\xB0");
  cp_from_utf8(b, "x\xE6\x97\xA5y", 60);                                      // 日 -> ?
  CHECK_STR(b, "x?y");
  cp_from_utf8(b, "  a \t\n b  ", 60); CHECK_STR(b, "a b");
  cp_from_utf8(b, "\xE2\x9D\xA4\xEF\xB8\x8F love", 60); CHECK_STR(b, "love");  // ❤️
  CHECK_EQ(cp_from_utf8(b, "abcdef", 3), 3); CHECK_STR(b, "abc");
  cp_from_utf8(b, "caf\xC3\xA9 \xC3\x91o\xC3\xB1o", 60); CHECK_STR(b, "caf\xC0 \xDBo\xCFo");
  cp_from_utf8(b, "\xD0", 60); CHECK_STR(b, "?");                             // cut sequence
  DONE();
}
