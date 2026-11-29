// Track records in their pages (common code: used from every bank).
#include "ts.h"
#include "net.h"

track_t *track_at(uint16_t i)
{
  PAGE3(PG_TRACKS + (uint8_t)(i >> 5));
  return (track_t *)(WIN3 + ((i & 31) << 9));
}
