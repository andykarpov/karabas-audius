#include "check.h"
#include "../../src/fmt.h"

int main(void)
{
  char b[32], *e;
  e = fmt_u32(b, 0); CHECK_STR(b, "0"); CHECK_EQ(e - b, 1);
  fmt_u32(b, 4294967295u); CHECK_STR(b, "4294967295");
  fmt_hex16(b, 0x1A0F); CHECK_STR(b, "1A0F");
  e = fmt_str(b, "Last key: "); e = fmt_hex16(e, 0x101); e = fmt_str(e, " ("); fmt_u32(e, 7);
  CHECK_STR(b, "Last key: 0101 (7");
  DONE();
}
