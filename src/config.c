#include <string.h>
#include "config.h"
#include "ini.h"
#include "fatfs/ff.h"
#include "ts.h"

wifi_cfg_t wcfg;
extern uint8_t sd_card;            // sd.c
static FATFS fs;
static FIL f;
static ini_t ini;

// the file text in page PG_SCRATCH (window 3)
#define INI_CAP 2048
#define ini_buf ((char *)WIN3)

static uint16_t load(const char *path)
{
  UINT n;
  PAGE3(PG_SCRATCH);
  if (f_open(&f, path, FA_READ)) return 0;
  if (f_read(&f, ini_buf, INI_CAP - 1, &n)) n = 0;
  f_close(&f);
  ini_buf[n] = 0;
  return (uint16_t)n;
}

static char lower(char c) { return (c >= 'A' && c <= 'Z') ? c + 32 : c; }

// "key: value" or "key = value" of the old client, the key case-insensitive
static void zifi_value(const char *line, const char *key, char *out, uint8_t max)
{
  uint8_t n;
  while (*line == ' ' || *line == '\t') line++;
  for (n = 0; key[n]; n++)
    if (lower(line[n]) != key[n]) return;
  line += n;
  while (*line == ' ' || *line == '\t') line++;
  if (*line != ':' && *line != '=') return;
  line++;
  while (*line == ' ' || *line == '\t') line++;
  for (n = 0; n < max - 1 && line[n] && line[n] != '\r' && line[n] != '\n'; n++) out[n] = line[n];
  while (n && (out[n - 1] == ' ' || out[n - 1] == '\t')) n--;
  out[n] = 0;
}

static uint8_t from_card(void)
{
  uint16_t n;
  char v[4], *p, *e;
  if (f_mount(&fs, "", 1)) return 0;
  if ((n = load(CFG_PATH))) {
    ini_init(&ini, ini_buf, INI_CAP, n);
    ini_get(&ini, "zifi32", "ssid", wcfg.ssid, sizeof wcfg.ssid);
    ini_get(&ini, "zifi32", "password", wcfg.pass, sizeof wcfg.pass);
    if (ini_get(&ini, "zifi32", "autoconnect", v, sizeof v)) wcfg.autoconn = v[0] == '1';
    if (wcfg.ssid[0]) return 1;
  }
  if (load(ZIFI_INI)) {
    for (p = ini_buf; *p; p = e) {
      for (e = p; *e && *e != '\n'; e++) ;
      if (*e) *e++ = 0;
      zifi_value(p, "ssid", wcfg.ssid, sizeof wcfg.ssid);
      zifi_value(p, "password", wcfg.pass, sizeof wcfg.pass);
    }
    wcfg.from_zifi = 1;
    if (wcfg.ssid[0]) return 1;
  }
  return 0;
}

uint8_t wifi_cfg_read(void) BANKED
{
  uint8_t c;
  for (c = 0; c < 2; c++) {
    memset(&wcfg, 0, sizeof wcfg);
    wcfg.autoconn = 1;
    sd_card = c;
    if (from_card()) { wcfg.card = c + 1; f_mount(0, "", 0); return 1; }
    f_mount(0, "", 0);
  }
  memset(&wcfg, 0, sizeof wcfg);
  return 0;
}
