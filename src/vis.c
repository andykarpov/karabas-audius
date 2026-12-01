// The spectrum analyzer of the playing screen (vis.h)
#include "vis.h"

uint8_t vis_px(uint8_t level)
{
  uint16_t p;
  if (level <= 24) return 0;                 // -48 dB or less
  p = (uint16_t)(level - 24) * 3 / 4;
  return p > VIS_H ? VIS_H : (uint8_t)p;
}

void vis_step(vis_t *v, const uint8_t *levels)
{
  uint8_t i, n, f;
  for (i = 0; i < VIS_BANDS; i++) {
    n = vis_px(levels[i]);
    if (n >= v->h[i]) v->h[i] = n;
    else {
      f = 1 + v->h[i] / 12;
      v->h[i] = v->h[i] > n + f ? v->h[i] - f : n;
    }
    if (v->h[i] >= v->cap[i]) { v->cap[i] = v->h[i]; v->hold[i] = VIS_CAP_HOLD; }
    else if (v->hold[i]) v->hold[i]--;
    else v->cap[i]--;
  }
}

void vis_clear(vis_t *v)
{
  uint8_t i;
  for (i = 0; i < VIS_BANDS; i++) v->h[i] = v->cap[i] = v->hold[i] = 0;
}
