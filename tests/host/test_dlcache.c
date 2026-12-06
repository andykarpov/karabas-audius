#include "check.h"
#include "../../src/ft.h"
#include "../../src/dlcache.h"

uint8_t ft_faults;
static uint16_t pos, reads, mismatch, flushes, fail_flush;
static uint8_t fail_idle, fail_sync;
static unsigned copies, appends, swaps, drops, syncs;
static uint32_t args[3];
static uint8_t argn;
static uint16_t commits_before;

void ft_c(uint32_t value) { if (argn < 3) args[argn++] = value; }
void ft_cmd(uint32_t value)
{
  argn = 0;
  if (value == CMD_MEMCPY) ++copies;
  if (value == CMD_APPEND) ++appends;
  if (value == CMD_SWAP) ++swaps;
}
void ft_flush(void) { if (++flushes == fail_flush) ++ft_faults; }
void ft_drop(void) { ++drops; }
uint8_t ft_idle(void)
{
  if (fail_idle) { fail_idle = 0; ++ft_faults; }
  return 1;
}
uint16_t ft_rd16(uint32_t address)
{
  CHECK_EQ(address, FT_REG_CMD_DL);
  return ++reads == mismatch ? pos ^ 4 : pos;
}
uint8_t ft_sync(void)
{
  ++syncs;
  CHECK_EQ(dlc_commits, commits_before); // must not publish before execution
  return !fail_sync;
}
static void reset(void)
{
  pos = reads = mismatch = flushes = fail_flush = 0;
  fail_idle = fail_sync = 0;
  copies = appends = swaps = drops = syncs = 0;
  argn = 3;
  dlc_reset();
  commits_before = dlc_commits;
}
static void build(uint8_t slot, uint16_t key, uint16_t begin, uint16_t end)
{
  pos = begin;
  CHECK_EQ(dlc_begin(slot, key), 1);
  pos = end;
  dlc_end(slot);
}
int main(void)
{
  reset(); build(0, 7, 64, 128);
  CHECK_EQ(copies, 1); CHECK_EQ(syncs, 1);
  CHECK_EQ(args[0], DLC_ADDR); CHECK_EQ(args[1], FT_RAM_DL + 64); CHECK_EQ(args[2], 64);
  CHECK_EQ(dlc_commits, commits_before + 1);
  CHECK_EQ(dlc_begin(0, 7), 0); CHECK_EQ(appends, 1);
  ++ft_faults; CHECK_EQ(dlc_begin(0, 7), 1); CHECK_EQ(appends, 1);

  reset(); build(0, 7, 64, 128); commits_before = dlc_commits;
  build(1, 8, 128, 256); commits_before = dlc_commits;
  ++ft_faults;
  CHECK_EQ(dlc_begin(0, 7), 1); CHECK_EQ(dlc_begin(1, 8), 1);
  CHECK_EQ(appends, 0); // every slot is invalidated, not only the active one

  reset(); fail_sync = 1; build(0, 7, 64, 128);
  CHECK_EQ(dlc_commits, commits_before); CHECK_EQ(dlc_begin(0, 7), 1);
  CHECK_EQ(appends, 0);

  reset(); pos = 64; CHECK_EQ(dlc_begin(0, 7), 1);
  ++ft_faults; pos = 128; dlc_end(0);
  CHECK_EQ(copies, 0); CHECK_EQ(dlc_begin(0, 7), 1);

  reset(); fail_idle = 1; build(0, 7, 64, 128);
  CHECK_EQ(copies, 0); // failed begin must not reuse a previous start offset
  reset(); pos = 64; CHECK_EQ(dlc_begin(0, 7), 1);
  fail_idle = 1; pos = 128; dlc_end(0); CHECK_EQ(copies, 0);

  reset(); mismatch = 2; build(0, 7, 64, 128); CHECK_EQ(copies, 0);
  reset(); mismatch = 4; build(0, 7, 64, 128); CHECK_EQ(copies, 0);
  reset(); build(0, 7, 0x2004, 0x2010); CHECK_EQ(copies, 0);
  reset(); build(0, 7, 64, 0x2004); CHECK_EQ(copies, 0);
  reset(); build(0, 7, 65, 128); CHECK_EQ(copies, 0);
  reset(); build(0, 7, 64, 129); CHECK_EQ(copies, 0);
  reset(); build(0, 7, 128, 64); CHECK_EQ(copies, 0);
  reset(); build(0, 7, 64, 64); CHECK_EQ(copies, 0);
  reset(); build(0, 7, 0, DLC_SIZE + 4); CHECK_EQ(copies, 0);
  reset(); build(0, 7, 0x1000, 0x2000); CHECK_EQ(copies, 1); CHECK_EQ(args[2], DLC_SIZE);
  reset(); build(DLC_N, 7, 64, 128); CHECK_EQ(copies, 0);

  reset(); dlc_frame_begin(); CHECK_EQ(dlc_frame_end(), 1); CHECK_EQ(swaps, 1);
  reset(); dlc_frame_begin(); ++ft_faults;
  CHECK_EQ(dlc_frame_end(), 0); CHECK_EQ(swaps, 0); CHECK_EQ(drops, 1);
  reset(); dlc_frame_begin(); fail_flush = 1;
  CHECK_EQ(dlc_frame_end(), 0); CHECK_EQ(swaps, 0); CHECK_EQ(drops, 1);
  reset(); dlc_frame_begin(); fail_flush = 2;
  CHECK_EQ(dlc_frame_end(), 0); CHECK_EQ(drops, 1);
  DONE();
}
