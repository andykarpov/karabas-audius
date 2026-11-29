// Fetching Audius lists through the ZiFi32 (bank BANK_NET): the response object is read in 16 KB
// pieces into page PG_JSON and parsed on the fly; the tracks go to the pages PG_TRACKS...
#pragma once
#include <stdint.h>
#include "bank.h"
#include "audius.h"

#define TRACKS_MAX  (TRACK_PAGES * 32)

typedef struct {
  uint8_t err;               // ZF_* of the step that failed, 0 = ok
  uint8_t step;              // 1 GET, 2 READ (where err happened); 3 JSON malformed
  uint8_t status;            // the ESP STATUS then
  uint32_t bytes;            // the size of the response
  uint16_t count;            // tracks kept
} fetch_t;

extern fetch_t fetch;
extern uint16_t track_count;

uint8_t net_fetch(const char *url) BANKED;          // ZF_OK or the error (also in fetch)
// the cover of track i (150x150, big: 480x480) decoded into RAM_G at addr (RGB565): 0 ok, FF no
// cover, FE too big, FD the FT812 did not finish, else ZF_*
uint8_t net_cover(uint16_t i, uint32_t addr, uint8_t big) BANKED;
// the stream of track id (/tracks?id=): 0 ok (stream.url, stream.mirrors of audius.h), else ZF_* / FF
uint8_t net_stream(const char *id) BANKED;
// the URL of source k (0 = stream.url, 1.. the mirrors), NULL when there is none; in RAM
const char *net_source(uint8_t k) BANKED;
// the record of track i in window 3 (maps its page: PAGE3)
track_t *track_at(uint16_t i);
