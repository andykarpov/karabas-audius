// Streaming JSON scanner: bytes in any pieces, a callback for every container and every scalar with
// the path of keys that leads to it. Portable C (host tests); no allocation, no recursion.
// Strings are decoded (escapes, \uXXXX with surrogate pairs -> UTF-8) and cut to JS_VAL_MAX - 1
// bytes at a character boundary; keys are cut to JS_KEY_MAX - 1 bytes.
// One scanner (the global js): its state at fixed addresses is much faster on the Z80 (SDCC) than
// through a pointer.
#pragma once
#include <stdint.h>

#define JS_DEPTH   8
#define JS_KEY_MAX 16
#define JS_VAL_MAX 160

enum { JS_OBJ_START = 1, JS_OBJ_END, JS_ARR_START, JS_ARR_END, JS_STRING, JS_NUMBER, JS_TRUE,
       JS_FALSE, JS_NULL, JS_LONG };

// depth = the number of open containers: at JS_*_START / JS_*_END it counts the container itself
// (its key is key[depth]), at a scalar it counts those around it (its key is key[depth + 1]).
// key[d] = the key under which container d was entered, "" for array items and the root.
typedef void (*js_cb)(uint8_t ev);
// asked when a key has been read (js.key[js.depth + 1]): 0 = skip its value whole (a string, a
// number or a container with all inside it) without events; 1 = wanted; 2 = wanted, and a string
// value goes into the long buffer of js_long (event JS_LONG instead of JS_STRING); NULL = all wanted
typedef uint8_t (*js_want)(void);

typedef struct {
  uint8_t depth;                      // open containers
  uint8_t arr[JS_DEPTH + 2];          // 1: level d is an array
  char key[JS_DEPTH + 2][JS_KEY_MAX]; // see above
  char val[JS_VAL_MAX];               // the scalar of JS_STRING / JS_NUMBER, 0-terminated
  uint8_t vlen, cut;                  // its length; 1 if it was cut
  uint8_t err;                        // 1: malformed input seen (scanning goes on)
} js_t;

extern js_t js;

void js_init(js_cb cb, js_want want);
void js_feed(const uint8_t *p, uint16_t n);
void js_end(void);                    // flushes a bare number at the very end
// the long buffer (a string longer than JS_VAL_MAX, e.g. a signed URL): up to max bytes + 0;
// js_long_len its length after JS_LONG, js_long_cut 1 if it did not fit
void js_long(char *buf, uint16_t max);
extern uint16_t js_long_len;
extern uint8_t js_long_cut;
