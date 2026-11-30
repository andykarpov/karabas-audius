// Audius API responses -> fixed track records. The parsing part is portable C (host tests); the
// network part (net.c) fetches through the ZiFi32 and pages the records.
#pragma once
#include <stdint.h>
#include "json.h"

// api.audius.co (Google Trust Services, GTS Root R4 cross-signed by GlobalSign) does not open on the
// ZiFi32 firmware 939d224 (HTTP_GET status #B2; fixed in the build of karabas-go #82); the discovery
// node of Audius serves the same API with a Let's Encrypt certificate (board check 2026-11-29)
#define API_BASE   "https://discoveryprovider.audius.co/v1"
#define APP_NAME_Q "app_name=karabas-audius"

// a track record: 512 bytes, 32 to a 16 KB page; strings are UTF-8, 0-terminated, cut at a
// character boundary
#define TF_STREAM  0x01               // access.stream and is_streamable, not deleted, available
#define TF_ART     0x02               // art holds the 150x150 cover URL (480x480: same with "480x480")
#define TF_NOART   0x04               // net.c: no host gave the cover (not tried again)
#define TF_NOBIG   0x08               //   the same for the 480x480 one
#define ART_HOSTS  4                  // the host of art and the mirrors of artwork.mirrors (net.c)
typedef struct {
  char id[16];
  uint16_t duration;                  // seconds
  uint8_t flags;
  uint8_t pad;
  uint32_t plays;
  char title[128];
  char artist[64];                    // user.name
  char handle[32];                    // user.handle
  char genre[32];
  char art[128];
  uint8_t art_host[ART_HOSTS];        // net.c: indexes in its host table, 0xFF none
  char user_id[16];                   // user.id (/users/{id}/tracks)
  uint8_t spare[84];
} track_t;

// the stream of a track (tracks_stream(1), the request of one track: /tracks?id=...): the signed
// URL (~520 characters, valid for a while: fetched right before playing) and the mirrors of
// stream.mirrors (scheme + host), each serving the same path and query
#define MIRRORS 3
typedef struct {
  char url[640];
  char mirror[MIRRORS][48];
  uint8_t mirrors;
  uint8_t cut;                        // 1: the URL did not fit
} stream_t;
extern stream_t stream;
void tracks_stream(uint8_t on);       // 1: capture the stream of the tracks (cleared at each track)

// artwork.mirrors of the track given to `got` (scheme + host, serving the path of art)
typedef struct {
  char host[MIRRORS][48];
  uint8_t n;
} art_mirrors_t;
extern art_mirrors_t art_mirrors;

// the parser: fills cur, calls `got` for every track of the "data" array that can be streamed
typedef void (*track_cb)(const track_t *t);
void tracks_begin(track_cb got);
void tracks_feed(const uint8_t *p, uint16_t n);
uint16_t tracks_end(void);            // the number of tracks given to `got`
uint8_t tracks_error(void);           // 1: the JSON was malformed
