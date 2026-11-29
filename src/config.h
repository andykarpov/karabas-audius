// The Wi-Fi network for the ZiFi32: the ESP keeps none across a reset (F12 may restart it, a flag of
// TS-BIOS), so every start joins the network of /zifi/gopher.ini ([zifi32] ssid, password,
// autoconnect; the file of karabas-gopher), else of /zifi/ZIFI.INI of the old ZiFi client
// ("SSID: x" / "password: y"). Looked up on SD1, then SD2. Bank BANK_FS.
#pragma once
#include <stdint.h>
#include "bank.h"

#define CFG_PATH  "/zifi/gopher.ini"
#define ZIFI_INI  "/zifi/ZIFI.INI"

typedef struct {
  char ssid[33];
  char pass[64];
  uint8_t autoconn;      // 0: autoconnect = 0 in gopher.ini (then we do not join)
  uint8_t card;          // where it was found: 1 SD1, 2 SD2, 0 nowhere
  uint8_t from_zifi;     // 1: from ZIFI.INI
} wifi_cfg_t;

extern wifi_cfg_t wcfg;
uint8_t wifi_cfg_read(void) BANKED;   // 1 if a network was found
