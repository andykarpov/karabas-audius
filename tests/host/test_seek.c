#include <stdint.h>
#include "check.h"
#include "../../src/seek.h"

int main(void)
{
  uint32_t len;
  uint16_t dur, t;
  /* the step: bounds 0 and the end (the end = next track), no bound when the length is not known */
  CHECK_EQ(seek_step(5, -10, 200), 0);
  CHECK_EQ(seek_step(100, -10, 200), 90);
  CHECK_EQ(seek_step(195, 10, 200), 200);
  CHECK_EQ(seek_step(150, 60, 200), 200);
  CHECK_EQ(seek_step(150, 10, 0), 160);
  CHECK_EQ(seek_step(65530, 60, 0), 65535);
  /* the byte of a time: len * t / dur exactly, also where len * t passes 2^32 */
  CHECK_EQ(seek_offset(0, 0, 10), 0);
  CHECK_EQ(seek_offset(1000, 10, 5), 500);
  CHECK_EQ(seek_offset(1000, 10, 10), 1000);
  CHECK_EQ(seek_offset(1000, 10, 99), 1000);
  CHECK_EQ(seek_offset(1000, 10, 0), 0);
  /* 2 h of 320 kbit/s: 288 MB */
  len = 288000000UL; dur = 7200;
  CHECK_EQ(seek_offset(len, dur, 3600), 144000000UL);
  for (dur = 1; dur < 10000; dur += 997)
    for (len = 7; len < 400000000UL; len = len * 3 + 12345)
      for (t = 0; t <= dur; t += dur / 7 + 1)
        CHECK_EQ(seek_offset(len, dur, t), (uint32_t)((uint64_t)len * t / dur));
  DONE();
}
