#pragma once
#include <stdint.h>

// Bank UI only. RAM_G cache follows the fonts and does not overlap the JPEG.
#define DLC_ADDR 0xE0000UL
#define DLC_SIZE 0x1000
#define DLC_N 5
enum { DLC_HEADER, DLC_TRACK, DLC_CONTROLS, DLC_BOTTOM, DLC_VIS };
void dlc_reset(void);
uint8_t dlc_begin(uint8_t slot, uint16_t key); // 1: render, 0: appended confirmed cache
void dlc_end(uint8_t slot);
void dlc_frame_begin(void);
uint8_t dlc_frame_end(void);                 // never swap a frame with a known FIFO fault
extern uint16_t dlc_invalidations, dlc_commits;
