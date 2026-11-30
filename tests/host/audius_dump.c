// audius_dump FILE [SEED [s]]: (s: also the stream URL and mirrors of each track) the track parser of src/audius.c over FILE, fed in pieces of 1..3000 bytes
// (random, SEED; 0 = the whole file at once); prints one line per track:
//   id \t duration \t plays \t flags \t title \t artist \t handle \t genre \t art \t art mirrors (spaces)
// and "count N err E" at the end. tests/test_audius.py compares it with Python's json module.
#include <stdio.h>
#include <stdlib.h>
#include "../../src/audius.h"

static void put(const char *s)
{
  for (; *s; s++) {
    if (*s == '\t') fputs("\\t", stdout);
    else if (*s == '\n') fputs("\\n", stdout);
    else if (*s == '\r') fputs("\\r", stdout);
    else if (*s == '\\') fputs("\\\\", stdout);
    else putchar(*s);
  }
}

static int with_stream;

static void got(const track_t *t)
{
  put(t->id); printf("\t%u\t%lu\t%u\t", t->duration, (unsigned long)t->plays, t->flags);
  put(t->title); putchar('\t');
  put(t->artist); putchar('\t');
  put(t->handle); putchar('/'); put(t->user_id); putchar('\t');
  put(t->genre); putchar('\t');
  put(t->art);
  { uint8_t i; for (i = 0; i < art_mirrors.n; i++) { putchar(i ? ' ' : '\t'); put(art_mirrors.host[i]); } }
  if (!art_mirrors.n) putchar('\t');
  if (with_stream) {
    uint8_t i;
    printf("\t%u\t", stream.cut);
    put(stream.url);
    for (i = 0; i < stream.mirrors; i++) { putchar('\t'); put(stream.mirror[i]); }
  }
  putchar('\n');
}

int main(int argc, char **argv)
{
  FILE *f = fopen(argv[1], "rb");
  static unsigned char buf[1 << 22];
  size_t n, pos = 0;
  unsigned seed = argc > 2 ? (unsigned)atoi(argv[2]) : 0;
  with_stream = argc > 3;
  if (!f) return 2;
  n = fread(buf, 1, sizeof buf, f);
  fclose(f);
  srand(seed);
  tracks_begin(got);
  tracks_stream(with_stream);
  while (pos < n) {
    size_t k = seed ? 1 + (size_t)rand() % 3000 : n - pos;
    if (k > n - pos) k = n - pos;
    if (k > 65535) k = 65535;
    tracks_feed(buf + pos, (uint16_t)k);
    pos += k;
  }
  n = tracks_end();
  printf("count %u err %u\n", (unsigned)n, tracks_error());
  return 0;
}
