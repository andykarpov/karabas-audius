// Fetching Audius lists through the ZiFi32 (bank BANK_NET): the response object is read in 16 KB
// pieces into page PG_JSON and parsed on the fly; the tracks go to the pages PG_TRACKS...
#pragma once
#include <stdint.h>
#include "bank.h"
#include "audius.h"

#define TRACKS_MAX  (TRACK_PAGES * 32)   // a list; track i of list l is record l * TRACKS_MAX + i
#define L_TREND  0
#define L_SEARCH 1
#define L_GENRE  2
#define L_ARTIST 3

typedef struct {
  uint8_t err;               // ZF_* of the step that failed, 0 = ok
  uint8_t step;              // 1 GET, 2 READ (where err happened); 3 JSON malformed
  uint8_t status;            // the ESP STATUS then
  uint32_t bytes;            // the size of the response
  uint16_t count;            // tracks kept
} fetch_t;

extern fetch_t fetch;
extern uint8_t list_cur;                 // the list net_fetch fills
extern uint16_t list_n[LISTS];           // the tracks of each list
#define track_count (list_n[list_cur])
#define LIST_REC(l, i) ((uint16_t)(l) * TRACKS_MAX + (i))   // the record of track i of list l

// the tracks of url into list list_cur: from the start, or after those it has (more: the next
// page of a request with offset); ZF_OK or the error (also in fetch)
uint8_t net_fetch(const char *url, uint8_t more) BANKED;
// the cover of track i (150x150, big: 480x480) decoded into RAM_G at addr (RGB565) from the cache
// of JPEGs in pages: 0 ok, FF no cover, FB not in the cache (a NJ_COVER job fetches it), FD the
// FT812 did not take it, FC not a whole JPEG
uint8_t net_cover(uint16_t i, uint32_t addr, uint8_t big) BANKED;
#define COV_NONE   0                  // net_cover_state: no cover (none, or no host had it)
#define COV_CACHED 1                  //   in the cache: net_cover is quick
#define COV_NET    2                  //   net_cover fetches it
uint8_t net_cover_state(uint16_t i, uint8_t big) BANKED;
extern char cov_host[40];             // the host of the last cover fetch, without https://
extern uint8_t cov_status;            // the ESP status after it
// jobs: fetches that go on while the main loop runs, one at a time (zifi32.c: one GET at a time).
// NJ_STREAM: /tracks?id= of the track parsed into stream (audius.h) and the order of its sources;
// NJ_COVER: its 480x480 into the JPEG cache (then net_cover is quick)
#define NJ_NONE   0
#define NJ_STREAM 1
#define NJ_COVER  2
// starts a job for record rec: 0 started; else none (FF no cover to fetch, F9 a job runs, ZF_*)
uint8_t net_job_start(uint8_t type, uint16_t rec) BANKED;
// a step of the job (call it every pass): the NJ_ type of a job that has just ended (its result in
// net_job_r: 0 ok, FA given up; record net_job_rec, track net_job_id), NJ_NONE otherwise
uint8_t net_job_step(void) BANKED;
uint8_t net_job_type(void) BANKED;       // the job running, NJ_NONE
// the job (unless it is for record keep) is given up: its GET still runs to its end (the ESP
// cannot stop it), then no other host is tried and a stream answer is dropped
void net_job_cancel(uint16_t keep) BANKED;
extern uint8_t net_job_r;
extern uint16_t net_job_rec;
extern char net_job_id[16];
// the URL of the k-th source to try (stream.url or a mirror, hosts that answered first), NULL
// when there is none; in RAM
const char *net_source(uint8_t k) BANKED;
// what source k gave: 1 sound, 0 it failed (the host table learns it)
void net_source_result(uint8_t k, uint8_t ok) BANKED;
// record r (LIST_REC) in window 3 (maps its page: PAGE3)
track_t *track_at(uint16_t i);
