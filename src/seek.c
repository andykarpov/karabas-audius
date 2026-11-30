// Seek in a track played from a URL: see seek.h
#include "seek.h"

uint16_t seek_step(uint16_t now, int16_t d, uint16_t dur)
{
  int32_t t = (int32_t)now + d;
  if (t < 0) t = 0;
  if (dur && t > dur) t = dur;
  if (t > 0xFFFF) t = 0xFFFF;
  return (uint16_t)t;
}

uint32_t seek_offset(uint32_t len, uint16_t dur, uint16_t t)
{
  if (!dur) return 0;
  if (t >= dur) return len;
  // len * t / dur = (len / dur) * t + (len % dur) * t / dur; (len % dur) * t < 2^32
  return len / dur * t + len % dur * t / dur;
}
