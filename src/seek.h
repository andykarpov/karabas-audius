// Seek in a track played from a URL (AUDIO_URL_FILE): the time after a key, the byte of a time.
// Plain C, tested on the host (tests/host/test_seek.c); bank BANK_UI.
#pragma once
#include <stdint.h>

// the time after a step of d seconds from now: 0 .. dur (dur = the end: the player goes to the next
// track); dur 0 (not known): no upper bound
uint16_t seek_step(uint16_t now, int16_t d, uint16_t dur);
// the byte of second t of a file of len bytes and dur seconds (a constant bit rate: MP3 320k of
// Audius): len * t / dur without an overflow of 32 bits; len for t >= dur, 0 for dur 0
uint32_t seek_offset(uint32_t len, uint16_t dur, uint16_t t);
