#include <string.h>
#include "hosts.h"

typedef char name_t[HOST_LEN];
#ifdef __SDCC
#include "ts.h"
static name_t *NAMES(void) { PAGE3(PG_HOSTS); return (name_t *)WIN3; }
#else
static name_t names_buf[HOSTS_MAX];
static name_t *NAMES(void) { return names_buf; }
#endif

#define GOOD   0x80                   // state: answered (cleared by a failure)
#define FAILS  0x0F                   //   failures to open, in a row
#define BAD    2                      //   this many: left out

static uint8_t count;
static uint8_t state[HOSTS_MAX];

void hosts_reset(void)
{
  count = 0;
  memset(state, 0, sizeof state);
}

uint8_t url_path(const char *url)
{
  uint8_t i, n = 0;
  for (i = 0; url[i] && i < 255; i++)
    if (url[i] == '/' && ++n == 3) return i;
  return 0;
}

uint8_t host_add(const char *url)
{
  name_t *names;
  uint8_t len = url_path(url), i;
  if (!len) {
    size_t n = strlen(url);
    if (n >= HOST_LEN) return HOST_NONE;
    len = (uint8_t)n;
  }
  if (!len || len >= HOST_LEN) return HOST_NONE;
  names = NAMES();
  for (i = 0; i < count; i++)
    if (!memcmp(names[i], url, len) && !names[i][len]) return i;
  if (count == HOSTS_MAX) return HOST_NONE;
  memcpy(names[count], url, len);
  names[count][len] = 0;
  state[count] = 0;
  return count++;
}

void host_get(uint8_t i, char *d)
{
  name_t *names = NAMES();
  if (i >= count) { d[0] = 0; return; }
  memcpy(d, names[i], HOST_LEN);
}

void host_result(uint8_t i, uint8_t r)
{
  uint8_t s;
  if (i >= count || r == HR_MISSING) return;
  s = state[i];
  if (r == HR_OK) s = GOOD;
  else if ((s & FAILS) < FAILS) s = (s & FAILS) + 1;   // GOOD cleared
  state[i] = s;
}

// the rank of a host: 0 answered, 1 + failures otherwise
static uint8_t rank(uint8_t i)
{
  uint8_t s = state[i];
  return s & GOOD ? 0 : 1 + (s & FAILS);
}

uint8_t host_order(const uint8_t *in, uint8_t n, uint8_t *out, uint8_t keep_bad)
{
  uint8_t r, k, m = 0, last = keep_bad ? 1 + FAILS : BAD;
  for (r = 0; r <= last; r++)
    for (k = 0; k < n; k++) {
      uint8_t h = in[k], j, dup = 0;
      if (h >= count || rank(h) != r) continue;
      for (j = 0; j < m; j++) dup |= out[j] == h;
      if (!dup) out[m++] = h;
    }
  return m;
}
