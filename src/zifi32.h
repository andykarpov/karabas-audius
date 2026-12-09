// ZiFi32: the ESP32-S3 on the SPI of the Z-controller (CS = #77 bit 4). From karabas-gopher
// src/net/zifi32.c; protocol: the ZiFi32 firmware of Korochinskiy (doc/esp32-spi-wifi.md,
// src/main/esp_spi_defs.h). Every wait has a timeout (frames of the Z80 interrupt).
#pragma once
#include <stdint.h>
#include "bank.h"

enum { ZF_OK, ZF_ERROR, ZF_TIMEOUT, ZF_BUSY };

typedef struct {
  uint8_t api;
  uint16_t feat;
  uint8_t ver[3];
  char build[24];          // GET_INFO_STR 2
} zf_info_t;

uint8_t zf_detect(zf_info_t *info) BANKED;           // 1 if a ZiFi32 answers GET_VER
uint8_t zf_netstate(void) BANKED;                    // 0 closed, 1 opening, 2 open, 3 closing, FF unknown
uint8_t zf_own_ip(char *ip) BANKED;                  // "a.b.c.d" or ""
uint8_t zf_last_status(void) BANKED;                 // the STATUS of the last failed command
uint8_t zf_join(const char *ssid, const char *pass) BANKED;   // ZF_OK when the network is up (30 s)

// GET of an http(s) URL (up to 1023 bytes) into a memory object of the ESP (PSRAM, up to 2 MB)
uint8_t zf_http_get(const char *url, uint8_t *handle, uint32_t *size) BANKED;
// Background GET: start, then poll (ZF_BUSY until done). With async HTTP protocol v1,
// other commands remain available; zf_busy reports only a legacy GET owning STATUS.
// On older firmware other zf_ calls must first wait for the GET.
uint8_t zf_get_start(const char *url) BANKED;
uint8_t zf_get_poll(uint8_t *handle, uint32_t *size) BANKED;
uint8_t zf_busy(void) BANKED;
// 1: the firmware takes AUDIO_GET_VIS during a GET (2026.12.06-ft), zf_audio_vis then gives levels
uint8_t zf_vis_sideband(void) BANKED;
// n (1..16384) bytes of the object from off into dst (RAM: window 3 or the data area)
uint8_t zf_read_obj(uint8_t handle, uint32_t off, uint8_t *dst, uint16_t n) BANKED;
void zf_delete_obj(uint8_t handle) BANKED;

// Optional Audius asset ELF embedded in the SPG. It decodes a 480x480 JPEG
// object already in ESP PSRAM and uploads RGB565 directly to FT812 RAM_G.
uint8_t zf_asset_init(void) BANKED;
uint8_t zf_asset_ready(void) BANKED;
uint8_t zf_asset_cover(uint8_t jpeg_handle, uint32_t jpeg_size) BANKED;
#ifdef TEST_JSON
uint8_t zf_asset_test_pages(uint8_t page, uint32_t size) BANKED;
#endif

// the audio player of the ESP (doc/esp32-audio.md of the firmware): its state registers 0x10..0x38
typedef struct {
  uint8_t state;           // 0 idle, 1 wait, 2 play, 3 drain, 4 ended, 5 error
  uint8_t fmt, channels, flags;     // flags: 1 seekable, 2 paused, 4 end, 8 from a URL, 0x10 connecting, 0x20 file
  uint32_t free, rate, played, total, buffered;
  uint16_t underruns;
  uint8_t error, bits;
  uint32_t bitrate;
  uint8_t meta_seq;
  uint32_t length, pos;    // AUDIO_URL_FILE only (an older firmware has other data there)
} zf_audio_t;
#define ZF_AF_SEEKABLE 0x01
#define ZF_AF_CONNECTING 0x10
#define ZF_ERR_INV_COMMAND 0x80

uint8_t zf_audio_url(const char *url) BANKED;        // AUDIO_URL: the ESP reads and plays the stream (radio)
// AUDIO_URL_FILE: the ESP plays the file of the URL with HTTP ranges (seek, the end is the end);
// ZF_ERROR with zf_last_status() == ZF_ERR_INV_COMMAND: an older firmware
uint8_t zf_audio_url_file(const char *url) BANKED;
uint8_t zf_audio_seek(uint32_t offset) BANKED;       // AUDIO_FLUSH: on from that byte of the file
uint8_t zf_audio_state(zf_audio_t *a) BANKED;
// AUDIO_GET_VIS: 20 bytes (16 band levels, peak L, R, flags, seq; 0.5 dB steps, 120 = 0 dB).
// During a background HTTP_GET this is a STATUS-preserving sideband snapshot, so the analyser
// keeps running without consuming the GET result. The first call switches analysis on; it stops
// 1 s after the last. ZF_ERR_INV_COMMAND means an older firmware. ZF_BUSY: a GET runs and the
// firmware has no sideband (older than 2026.12.06-ft), or the GET has just ended: no levels now.
uint8_t zf_audio_vis(uint8_t *lv) BANKED;
void zf_audio_stop(void) BANKED;
uint8_t zf_audio_pause(uint8_t on) BANKED;            // 1 pause, 0 on
uint8_t zf_audio_volume(uint8_t att) BANKED;         // attenuation, 0.5 dB steps, #FE silence
