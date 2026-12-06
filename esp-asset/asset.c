#include <stddef.h>
#include <stdint.h>
#include <string.h>
#include "tjpgd_rom.h"
#include "elf_services.h"

#define COVER_W 480u
#define COVER_H 480u
#define COVER_BYTES (COVER_W * COVER_H * 2u)

typedef struct { const uint8_t *p; uint32_t left; } Input;
static uint16_t pixels[COVER_W * COVER_H];
static uint8_t work[4096];

static UINT input(JDEC *jd, BYTE *dst, UINT count) {
  Input *in = (Input *)jd->device;
  if (count > in->left) count = in->left;
  if (dst) memcpy(dst, in->p, count);
  in->p += count; in->left -= count;
  return count;
}

static UINT output(JDEC *jd, void *bitmap, JRECT *r) {
  const uint8_t *src = (const uint8_t *)bitmap;
  uint32_t x, y, w = (uint32_t)r->right - r->left + 1u;
  (void)jd;
  if (r->right >= COVER_W || r->bottom >= COVER_H) return 0;
  for (y = r->top; y <= r->bottom; ++y)
    for (x = 0; x < w; ++x) {
      uint8_t rr = *src++, gg = *src++, bb = *src++;
      pixels[y * COVER_W + r->left + x] =
        (uint16_t)(((uint16_t)(rr & 0xf8) << 8) |
                   ((uint16_t)(gg & 0xfc) << 3) | (bb >> 3));
    }
  return 1;
}

int audius_asset_entry(int operation, int bytes, void *jpeg, void *unused2,
                       void *unused3, const ElfServices *services) {
  JDEC dec;
  Input in;
  JRESULT jr;
  (void)unused2; (void)unused3;
  if (operation != 1 || bytes < 4 || !jpeg || !services ||
      services->magic != ELF_SERVICES_MAGIC || services->version != 1 ||
      services->bytes < offsetof(ElfServices, ft_ramg_write) + sizeof(services->ft_ramg_write) ||
      !services->ft_ramg_write) return -1;
  in.p = (const uint8_t *)jpeg; in.left = (uint32_t)bytes;
  memset(&dec, 0, sizeof dec);
  jr = jd_prepare(&dec, input, work, sizeof work, &in);
  if (jr != JDR_OK) return 0x100 + jr;
  if (dec.width != COVER_W || dec.height != COVER_H) return 0x200;
  jr = jd_decomp(&dec, output, 0);
  if (jr != JDR_OK) return 0x300 + jr;
  return services->ft_ramg_write(0, pixels, COVER_BYTES);
}
