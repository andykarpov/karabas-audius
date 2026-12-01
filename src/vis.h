// The spectrum analyzer of the playing screen: the levels of AUDIO_GET_VIS (0x9B of the ESP:
// 16 bands 40 Hz .. 16 kHz, 0.5 dB steps, 120 = 0 dB) as bars of 0..VIS_H pixels with caps.
// Plain C, tested on the host (tests/host/test_vis.c); bank BANK_UI.
#pragma once
#include <stdint.h>

#define VIS_BANDS 16
#define VIS_H 72                 // pixels: -48 dB .. 0 dB, 1.5 px a dB
#define VIS_CAP_HOLD 30          // frames (60 Hz) a cap stays

typedef struct {
  uint8_t h[VIS_BANDS];          // the bars, pixels
  uint8_t cap[VIS_BANDS];
  uint8_t hold[VIS_BANDS];
} vis_t;

// a level of the ESP -> pixels
uint8_t vis_px(uint8_t level);
// once a frame with the levels of the ESP (VIS_BANDS bytes): a bar rises at once and falls
// 1 + h / 12 pixels a frame (fast when high); a cap stays VIS_CAP_HOLD frames, then sinks 1 a frame
void vis_step(vis_t *v, const uint8_t *levels);
// all down (no track, an older firmware)
void vis_clear(vis_t *v);
