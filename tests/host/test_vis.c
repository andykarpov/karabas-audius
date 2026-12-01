#include <stdint.h>
#include "check.h"
#include "../../src/vis.h"

int main(void)
{
  vis_t v;
  uint8_t lv[VIS_BANDS], i, f, last;
  /* the scale: -48 dB and less 0, 0 dB the top, over full scale still the top */
  CHECK_EQ(vis_px(0), 0);
  CHECK_EQ(vis_px(24), 0);
  CHECK_EQ(vis_px(120), VIS_H);
  CHECK_EQ(vis_px(127), VIS_H);
  CHECK_EQ(vis_px(72), 36);                  /* -24 dB: the middle */
  /* up at once */
  vis_clear(&v);
  for (i = 0; i < VIS_BANDS; i++) lv[i] = 120;
  vis_step(&v, lv);
  CHECK_EQ(v.h[0], VIS_H);
  CHECK_EQ(v.cap[0], VIS_H);
  /* silence: the bar falls fast from the top, slower low, all down in under 40 frames */
  for (i = 0; i < VIS_BANDS; i++) lv[i] = 0;
  last = VIS_H;
  for (f = 1; f <= 40 && v.h[0]; f++) {
    vis_step(&v, lv);
    CHECK(v.h[0] < last);
    last = v.h[0];
    if (f == 1) CHECK_EQ(v.h[0], VIS_H - 7);  /* 1 + 72 / 12 */
  }
  CHECK_EQ(v.h[0], 0);
  CHECK(f > 20);
  /* the cap held VIS_CAP_HOLD frames at the top, then sinking a pixel a frame, never under the bar */
  vis_clear(&v);
  for (i = 0; i < VIS_BANDS; i++) lv[i] = 120;
  vis_step(&v, lv);
  for (i = 0; i < VIS_BANDS; i++) lv[i] = 0;
  for (f = 1; f <= VIS_CAP_HOLD; f++) { vis_step(&v, lv); CHECK_EQ(v.cap[3], VIS_H); }
  vis_step(&v, lv);
  CHECK_EQ(v.cap[3], VIS_H - 1);
  for (f = 0; f < 200; f++) { vis_step(&v, lv); CHECK(v.cap[3] >= v.h[3]); }
  CHECK_EQ(v.cap[3], 0);
  /* a bar that comes back up takes the cap with it */
  lv[5] = 72;
  vis_step(&v, lv);
  CHECK_EQ(v.h[5], 36);
  CHECK_EQ(v.cap[5], 36);
  DONE();
}
