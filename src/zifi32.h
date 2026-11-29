// ZiFi32: the ESP32-S3 on the SPI of the Z-controller (CS = #77 bit 4). From karabas-gopher
// src/net/zifi32.c; protocol: the ZiFi32 firmware of Korochinskiy (doc/esp32-spi-wifi.md,
// src/main/esp_spi_defs.h). Every wait has a timeout (frames of the Z80 interrupt).
#pragma once
#include <stdint.h>
#include "bank.h"

enum { ZF_OK, ZF_ERROR, ZF_TIMEOUT };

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
// n (1..16384) bytes of the object from off into dst (RAM: window 3 or the data area)
uint8_t zf_read_obj(uint8_t handle, uint32_t off, uint8_t *dst, uint16_t n) BANKED;
void zf_delete_obj(uint8_t handle) BANKED;
