// Transactional display-list cache. Kept separate so the actual implementation
// can be tested with dropped copies, invalid CMD_DL reads and FIFO resets.
#include <string.h>
#include "ft.h"
#include "dlcache.h"

static uint16_t key[DLC_N], len[DLC_N], start;
static uint8_t epoch, active, frame_faults;
uint16_t dlc_invalidations, dlc_commits;

void dlc_reset(void)
{
  memset(len, 0, sizeof len);
  active = 0;
  epoch = ft_faults;
  ++dlc_invalidations;
}

static void check_epoch(void)
{
  if (epoch != ft_faults) dlc_reset();
}

static uint8_t position(uint16_t *dl)
{
  uint8_t faults = ft_faults;
  uint16_t second;
  ft_flush();
  while (!ft_idle()) ;             // driver has both tick and CPU iteration limits
  check_epoch();
  if (ft_faults != faults) return 0;
  *dl = ft_rd16(FT_REG_CMD_DL);
  second = ft_rd16(FT_REG_CMD_DL);  // idle: this pointer must not change
  return *dl == second && *dl <= 0x2000 && !(*dl & 3);
}

uint8_t dlc_begin(uint8_t slot, uint16_t value)
{
  check_epoch();
  active = 0;
  if (slot >= DLC_N) return 1;
  if (len[slot] && key[slot] == value) {
    ft_cmd(CMD_APPEND);
    ft_c(DLC_ADDR + (uint32_t)slot * DLC_SIZE);
    ft_c(len[slot]);
    return 0;
  }
  len[slot] = 0;
  key[slot] = value;
  if (position(&start)) active = slot + 1;
  return 1;
}

void dlc_end(uint8_t slot)
{
  uint16_t end, n;
  check_epoch();
  if (slot >= DLC_N || active != slot + 1) return;
  active = 0;
  if (!position(&end) || end <= start) return;
  n = end - start;
  if (n > DLC_SIZE) return;
  ft_cmd(CMD_MEMCPY);
  ft_c(DLC_ADDR + (uint32_t)slot * DLC_SIZE);
  ft_c(FT_RAM_DL + start);
  ft_c(n);
  // FIFO-empty alone does not prove execution (e.g. LOADIMAGE consuming data).
  // The driver's marker must execute AFTER this copy before publishing it.
  if (!ft_sync() || epoch != ft_faults) { dlc_reset(); return; }
  len[slot] = n;
  ++dlc_commits;
}

void dlc_frame_begin(void)
{
  check_epoch();
  frame_faults = ft_faults;
}

uint8_t dlc_frame_end(void)
{
  if (ft_faults != frame_faults) goto failed;
  ft_c(DL_DISPLAY());
  ft_flush();
  // A reset may have discarded DLSTART or half of the frame. Never publish
  // the remainder as an apparently successful display list.
  if (ft_faults != frame_faults) goto failed;
  ft_cmd(CMD_SWAP);
  ft_flush();
  if (ft_faults == frame_faults) return 1;
failed:
  ft_drop();
  dlc_reset();
  return 0;
}
