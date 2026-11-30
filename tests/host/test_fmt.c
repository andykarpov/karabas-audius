#include "check.h"
#include "../../src/fmt.h"

int main(void)
{
  char b[128], *e;
  e = fmt_u32(b, 0); CHECK_STR(b, "0"); CHECK_EQ(e - b, 1);
  fmt_u32(b, 4294967295u); CHECK_STR(b, "4294967295");
  fmt_hex16(b, 0x1A0F); CHECK_STR(b, "1A0F");
  e = fmt_str(b, "Last key: "); e = fmt_hex16(e, 0x101); e = fmt_str(e, " ("); fmt_u32(e, 7);
  CHECK_STR(b, "Last key: 0101 (7");
  fmt_mss(b, 0); CHECK_STR(b, "0:00");
  fmt_mss(b, 173); CHECK_STR(b, "2:53");
  fmt_mss(b, 3725); CHECK_STR(b, "1:02:05");
  fmt_ascii(b, "Ab \xD0\xA1\xF0\x9F\x8E\xAE!", 20); CHECK_STR(b, "Ab ?" "?!");   /* not a trigraph */
  fmt_ascii(b, "abcdef", 3); CHECK_STR(b, "abc...");
  fmt_ascii(b, "abc", 3); CHECK_STR(b, "abc");
  fmt_hex8(b, 0xB2); CHECK_STR(b, "B2");
  fmt_urlenc(b, "Drum & Bass/x~"); CHECK_STR(b, "Drum%20%26%20Bass%2Fx~");
  fmt_urlenc(b, "\x8C\xE3\xA7\xEB\xAA\xA0 \xF0\xF1\xEF\x9F\xB0"); /* Музыка Ёёя Я, … dropped */
  CHECK_STR(b, "%D0%9C%D1%83%D0%B7%D1%8B%D0%BA%D0%B0%20%D0%81%D1%91%D1%8F%D0%AF");
  DONE();
}
