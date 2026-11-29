// The hosts the covers and streams come from (scheme + host, "https://v.monophonic.digital"),
// with what this run learnt of each: a host that answered is tried first, one that failed to open
// twice (TLS, no route, timeout) is left out; a 4xx / 5xx answer (the file is not on that node)
// says nothing of the host. The names live in page PG_HOSTS: these functions map it into window 3.
#pragma once
#include <stdint.h>

#define HOSTS_MAX  64
#define HOST_LEN   64                 // with the 0
#define HOST_NONE  0xFF

#define HR_OK      1                  // host_result: the file came
#define HR_FAIL    0                  //   the connection failed
#define HR_MISSING 2                  //   the host answered without the file (no change)

void hosts_reset(void);
// the scheme + host of url (up to its third '/'): its index, HOST_NONE when the table is full or
// the name too long
uint8_t host_add(const char *url);
void host_get(uint8_t i, char *d);    // d: HOST_LEN bytes
void host_result(uint8_t i, uint8_t r);
// in[n] -> out: the hosts that are not bad, those that answered first, then by fewer failures, in
// their order otherwise; with keep_bad the bad ones last instead of left out. Returns the count.
uint8_t host_order(const uint8_t *in, uint8_t n, uint8_t *out, uint8_t keep_bad);
// the offset of the path in url (its third '/'), 0 when there is none
uint8_t url_path(const char *url);
