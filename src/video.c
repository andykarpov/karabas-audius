// Video watchdog and bounded ZX RS-232 diagnostics. Bank 3, called only while
// ZX owns SPI, at UI boundaries (never from an ISR or inside an ESP grant).
#include "video.h"
#include "ft.h"
#include "ts.h"
#include "spi_guard.h"
#ifdef FT_FIFO_READ5
#include <string.h>
uint16_t ft_retry_events, ft_retry_recovered, ft_retry_stops;
uint8_t ft_retry_streak, ft_retry_peak;
#ifdef FT_FIFO_REPAIR
#ifdef FT_FIFO_LOOP
uint8_t video_fifo_state, video_fifo_ready;
uint16_t video_fifo_attempts, video_fifo_done;
static uint16_t fifo_wait_tick, fifo_wait_budget;
static uint8_t fifo_local(void);
static void fifo_queue(uint8_t reason);
#else
uint8_t video_fifo_state, video_fifo_attempts, video_fifo_done, video_fifo_ready;
#endif
#endif
#endif

// AUDIO_RELEASE keeps the proven safety/recovery profile but never accesses
// the diagnostic UART and performs no diagnostic-only FT register reads.
#ifndef AUDIO_RELEASE
__sfr __banked __at(0xF8EF) UART_DATA;
__sfr __banked __at(0xF9EF) UART_IER;
__sfr __banked __at(0xFAEF) UART_FCR;
__sfr __banked __at(0xFBEF) UART_LCR;
__sfr __banked __at(0xFDEF) UART_LSR;
#endif

uint16_t video_restarts;
uint16_t video_cancels;
uint16_t video_probes, video_ui_commits;
static uint16_t checked, reported;
static uint8_t bad, recovering;
static uint8_t held_reported, held_spi;
#ifdef AUDIO_FPGA_ONLY
uint16_t video_zx_covers;
#endif
#ifdef AUDIO_BUS_DIAG
uint8_t video_hold;
uint8_t video_audio, video_cover;
uint16_t video_track;
#ifndef AUDIO_RELEASE
static uint8_t remote_count, remote_valid, remote_op, remote_ok, remote_crc_on;
static uint16_t remote_seq, remote_crc;
static char remote_line[12];
static uint16_t crc_byte(uint16_t crc, uint8_t b)
{
  uint8_t i;
  crc ^= (uint16_t)b << 8;
  for (i = 0; i < 8; ++i) crc = (crc << 1) ^ ((crc & 0x8000) ? 0x1021 : 0);
  return crc;
}
#endif
#endif

#ifndef AUDIO_RELEASE
static void put(uint8_t c)
{
  uint16_t budget = 512;
#ifdef AUDIO_BUS_DIAG
  if (remote_crc_on) remote_crc = crc_byte(remote_crc, c);
#endif
  while (!(UART_LSR & 0x20)) if (!--budget) return;
  UART_DATA = c;
}

static void text(const char *s) { while (*s) put(*s++); }
static void hex(uint32_t n, uint8_t digits)
{
  uint8_t v;
  while (digits--) {
    v = (uint8_t)(n >> (digits * 4)) & 15;
    put(v < 10 ? '0' + v : 'A' + v - 10);
  }
}
#else
// Macros intentionally do not evaluate arguments (including SPI reads).
#define text(s) ((void)0)
#define hex(n, digits) ((void)0)
#endif

#ifdef FT_READ_AB
static void read_counters(void)
{
  text("AV:R mode="); hex(ft_read_mode, 2);
  text(" set="); hex(ft_read_configured, 2);
  text(" transactions="); hex(ft_read_transactions, 8);
  text(" bytes="); hex(ft_read_bytes, 8); text("\r\n");
}
#endif

void video_handoff(void) BANKED
{
  text("AV:G phase="); hex(handoff_diag.phase, 2);
  text(" lock="); hex(spi_guard, 2);
  text(" call="); hex(handoff_diag.calls, 4);
  text(" gen="); hex(handoff_diag.generation, 8);
  text(" grant="); hex(handoff_diag.grants, 4);
  text(" ack="); hex(handoff_diag.acks, 4);
  text(" fail="); hex(handoff_diag.failures, 4);
  text(" dt="); hex(handoff_diag.elapsed, 4);
  text(" rc="); hex((uint32_t)handoff_diag.result, 8);
  text(" spi="); hex(SPI_CTRL, 2); text("\r\n");
}

#ifdef FT_FIFO_VERIFY
#ifndef AUDIO_RELEASE
static void fifo_bytes(const char *name, const uint8_t *p)
{
  uint8_t i;
  text(name);
  for (i = 0; i < ft_fifo_diag.size; ++i) hex(p[i], 2);
  text("\r\n");
}
#else
#define fifo_bytes(name, p) ((void)0)
#endif

void video_fifo_mismatch(void) BANKED
{
#ifdef FT_READ_AB
  read_counters();              // before any further diagnostic SPI reads
#endif
  text("AV:Q kind="); hex(ft_fifo_diag.kind, 2);
  text(" addr="); hex(ft_fifo_diag.address, 6);
  text(" len="); hex(ft_fifo_diag.size, 2);
  text(" old="); hex(ft_fifo_diag.old_wp, 4);
  text(" next="); hex(ft_fifo_diag.next_wp, 4);
  text(" tick="); hex(ticks, 4); text("\r\n");
  fifo_bytes("AV:QE ", ft_fifo_diag.expected);
  fifo_bytes("AV:Q1 ", ft_fifo_diag.first);
  fifo_bytes("AV:Q2 ", ft_fifo_diag.second);
}
#ifdef FT_FIFO_READ5
// Keep 48 extra bytes on the stack, not in the nearly full common data area.
// First failed read is already in .first. No UART or writes between retries.
// First match resets the streak and accepts THIS fragment, not the whole batch.
// Only five consecutive mismatches emit Q1..Q5 and return failure.
uint8_t video_fifo_retry5(void) BANKED
{
  uint8_t extra[3][16];
  uint8_t i;
  uint8_t *sample;
  ++ft_retry_events;
  ft_retry_streak = 1;
  if (!ft_retry_peak) ft_retry_peak = 1;
  for (i = 0; i != 4; ++i) {
    sample = i ? extra[i - 1] : ft_fifo_diag.second;
    ft_rdmem(ft_fifo_diag.address, sample, ft_fifo_diag.size);
    if (!memcmp(ft_fifo_diag.expected, sample, ft_fifo_diag.size)) {
      ft_retry_streak = 0;
      ++ft_retry_recovered;
      return 1;
    }
    ++ft_retry_streak;
    if (ft_retry_streak > ft_retry_peak) ft_retry_peak = ft_retry_streak;
  }
  ++ft_retry_stops;
  video_fifo_mismatch();
  fifo_bytes("AV:Q3 ", extra[0]);
  fifo_bytes("AV:Q4 ", extra[1]);
  fifo_bytes("AV:Q5 ", extra[2]);
  return 0;
}
#endif
#endif

uint8_t video_bus_hold(void) BANKED
{
#ifndef AUDIO_RELEASE
  uint8_t sample;
  if (!spi_guard) return 0;
  sample = SPI_CTRL; // reads the completion latch only; sends no SPI clocks
  if (!held_reported || sample != held_spi) {
    held_reported = 1; held_spi = sample;
    text("AV:BUS-FROZEN no-reclaim\r\n"); video_handoff();
  }
  return 1;
#else
  return spi_guard != SPI_ZX;
#endif
}

#ifdef AUDIO_BUS_DIAG
#ifndef AUDIO_RELEASE
static uint16_t hex4(const char *p)
{
  uint8_t i, c;
  uint16_t v = 0;
  for (i = 0; i != 4; ++i) {
    c = p[i];
    v = (v << 4) | (c <= '9' ? c - '0' : c - 'A' + 10);
  }
  return v;
}

/* Fixed framed requests: !SSSS O*CCCC LF; CRC16/CCITT-FALSE of !SSSS O.
 * One in flight, retry same sequence/op is idempotent. No reset/reclaim op.
 * A/N/J are returned to UI; S/R pause/resume UI scheduling, not audio.
 * FT_READ_AB adds 0..3, mode selection before the first R only. */
uint8_t video_remote(void) BANKED
{
  uint8_t c, i, op, action = 0, accepted = 1;
  uint16_t crc, seq;
  c = UART_LSR;
  if (c & 0x0E) remote_count = 0;
  if (!(c & 1)) return 0;
  c = UART_DATA;
  if (c == '\r') return 0;
  if (c != '\n') {
    if (c == '!') remote_count = 0;
    if (remote_count < sizeof remote_line) remote_line[remote_count++] = c;
    else remote_count = 0;
    return 0;
  }
  i = remote_count; remote_count = 0;
  if (i != sizeof remote_line || remote_line[0] != '!' ||
      remote_line[5] != ' ' || remote_line[7] != '*') return 0;
  for (i = 1; i < 12; ++i) {
    if (i >= 5 && i <= 7) continue;
    c = remote_line[i];
    if (!((c >= '0' && c <= '9') || (c >= 'A' && c <= 'F'))) return 0;
  }
  crc = 0xFFFF;
  for (i = 0; i < 7; ++i) crc = crc_byte(crc, remote_line[i]);
  if (crc != hex4(remote_line + 8)) return 0;
  seq = hex4(remote_line + 1); op = remote_line[6];
  if (remote_valid && seq == remote_seq) {
    accepted = op == remote_op ? remote_ok : 0;
  } else {
    remote_valid = 1; remote_seq = seq; remote_op = op;
    if (op == 'S') video_hold = 1;
    else if (op == 'P') {}
#ifdef FT_FIFO_LOOP
    else if (op == 'R' && spi_guard == SPI_REPAIR) video_hold = 0;
#endif
    else if (spi_guard) accepted = 0;
#ifdef FT_READ_AB
    else if (op >= '0' && op <= '3') {
      // Only before starting playback; cannot mix modes in a run or clear a fault.
      if (!video_hold || ft_read_configured == 2 || video_track != 0xFFFF || video_audio || handoff_diag.calls)
        accepted = 0;
      else {
        ft_read_mode = op - '0'; ft_read_configured = 1;
        ft_read_transactions = ft_read_bytes = 0;
      }
    }
    else if (op == 'R') {
      if (!ft_read_configured) accepted = 0;
      else { ft_read_configured = 2; video_hold = 0; }
    }
#else
    else if (op == 'R') video_hold = 0;
#endif
    else if (!video_hold && (op == 'A' || op == 'N' || op == 'J')) action = op;
    else accepted = 0;
    remote_ok = accepted;
  }
  remote_crc = 0xFFFF; remote_crc_on = 1;
  text("AD:"); hex(seq, 4); put(' '); put(op);
  text(" ok="); hex(accepted, 2);
  text(" hold="); hex(video_hold, 2);
  text(" lock="); hex(spi_guard, 2);
  text(" phase="); hex(handoff_diag.phase, 2);
  text(" call="); hex(handoff_diag.calls, 4);
  text(" grant="); hex(handoff_diag.grants, 4);
  text(" ack="); hex(handoff_diag.acks, 4);
  text(" fail="); hex(handoff_diag.failures, 4);
  text(" gen="); hex(handoff_diag.generation, 8);
  text(" rc="); hex((uint32_t)handoff_diag.result, 8);
  text(" spi="); hex(SPI_CTRL, 2);
  text(" audio="); hex(video_audio, 2);
  text(" track="); hex(video_track, 4);
  text(" cover="); hex(video_cover, 2);
#ifdef FT_FIFO_VERIFY
  text(" verify=01");
#endif
#ifdef FT_FIFO_READ5
  text(" direct=01 qreads=05");
  text(" qevents="); hex(ft_retry_events, 4);
  text(" qrecover="); hex(ft_retry_recovered, 4);
  text(" qstop="); hex(ft_retry_stops, 4);
  text(" qstreak="); hex(ft_retry_streak, 2);
  text(" qpeak="); hex(ft_retry_peak, 2);
  text(" writes="); hex(ft_write_diag.count, 4);
#ifdef FT_FIFO_REPAIR
  text(" repair=01 rmode=02 rstate="); hex(video_fifo_state, 2);
#ifdef FT_FIFO_LOOP
  text(" rattempt="); hex(video_fifo_attempts, 4);
  text(" rdone="); hex(video_fifo_done, 4);
  text(" rloop=01");
#else
  text(" rattempt="); hex(video_fifo_attempts, 2);
  text(" rdone="); hex(video_fifo_done, 2);
#endif
#endif
#endif
#ifdef AUDIO_FPGA_ONLY
  text(" fpga=01 bytes="); hex(ft_verified_bytes, 8);
  text(" blocks="); hex(ft_verified_batches, 4);
  text(" images="); hex(video_zx_covers, 4);
#endif
#ifdef FT_READ_AB
  text(" readab=01 rmode="); hex(ft_read_mode, 2);
  text(" rset="); hex(ft_read_configured, 2);
  text(" rtrans="); hex(ft_read_transactions, 8);
  text(" rbytes="); hex(ft_read_bytes, 8);
#endif
  crc = remote_crc; remote_crc_on = 0;
  put('*'); hex(crc, 4); text("\r\n");
  return action;
}
#else
uint8_t video_remote(void) BANKED { return 0; }
#endif
#endif

// Every timing register from HCYCLE through VSYNC1, then the pixel output.
static const uint16_t timing[] = { 888, 248, 640, 24, 132, 525, 44, 480, 9, 11 };

static uint8_t valid(void)
{
  uint8_t i;
  if (ft_rd8(FT_REG_ID) != FT_ID) return VIDEO_LINK;
  if (ft_rd8(FT_REG_CPURESET)) return VIDEO_CPU;
  for (i = 0; i < 10; ++i)
    if (ft_rd16(FT_REG_HCYCLE + (uint16_t)i * 4) != timing[i]) return VIDEO_TIMING;
  if (ft_rd8(FT_REG_PCLK) != 2 || ft_rd8(FT_REG_PCLK_POL) != 0 ||
      ft_rd8(FT_REG_CSPREAD) != 0 || ft_rd8(FT_REG_SWIZZLE) != 0 ||
      !(ft_rd16(FT_REG_GPIOX_DIR) & 0x8000) ||
      !(ft_rd16(FT_REG_GPIOX) & 0x8000)) return VIDEO_TIMING;
  return VIDEO_OK;
}

#ifndef AUDIO_RELEASE
static void snapshot(uint8_t event, uint8_t reason)
{
  uint8_t i;
  text("AV:"); put(event); text(" why="); hex(reason, 2);
  text(" n="); hex(video_restarts, 4);
  text(" tick="); hex(ticks, 4); text(" spi="); hex(SPI_CTRL, 2);
  text(" id="); hex(ft_rd8(FT_REG_ID), 2);
  text(" cpu="); hex(ft_rd8(FT_REG_CPURESET), 2);
  text(" pclk="); hex(ft_rd8(FT_REG_PCLK), 2);
  text(" frame="); hex(ft_rd32(FT_REG_FRAMES), 8);
  text(" clock="); hex(ft_rd32(FT_REG_CLOCK), 8);
  text(" rd="); hex(ft_rd16(FT_REG_CMD_READ), 4);
  text(" wr="); hex(ft_rd16(FT_REG_CMD_WRITE), 4);
  text(" dl="); hex(ft_rd16(FT_REG_CMD_DL), 4);
  text(" swap="); hex(ft_rd8(FT_REG_DLSWAP), 2);
  text(" timing=");
  for (i = 0; i < 10; ++i) {
    hex(ft_rd16(FT_REG_HCYCLE + (uint16_t)i * 4), 4); put(',');
  }
  text(" gpio="); hex(ft_rd16(FT_REG_GPIOX), 4);
  text(" dir="); hex(ft_rd16(FT_REG_GPIOX_DIR), 4);
  text("\r\n");
}

static void counters(void)
{
  text("AV:C reject="); hex(ft_frame_diag.rejects, 4);
  text(" rebase="); hex(ft_frame_diag.rebases, 4);
  text(" kind="); hex(ft_frame_diag.kind, 2);
  text(" tick="); hex(ft_frame_diag.tick, 4);
  text(" base="); hex(ft_frame_diag.base, 8);
  text(" first="); hex(ft_frame_diag.first, 8);
  text(" second="); hex(ft_frame_diag.second, 8);
  text(" cancel="); hex(video_cancels, 4);
  text(" fifo="); hex(ft_faults, 2);
  text(" probe="); hex(video_probes, 4);
  text(" ui="); hex(video_ui_commits, 4);
  text("\r\n");
}

static void evidence(void)
{
  uint8_t i, regs[128];
  counters();
  text("AV:W tick="); hex(ft_write_diag.tick, 4);
  text(" count="); hex(ft_write_diag.count, 4);
  text(" addr="); hex(ft_write_diag.address, 6);
  text(" len="); hex(ft_write_diag.size, 4);
  text("\r\n");
  // Compare a single burst with the individually addressed registers in F/f.
  // This is read-only and runs BEFORE reset, when ZX owns the SPI bus.
  ft_rdmem(FT_REG_CPURESET, regs, sizeof regs);
  text("AV:V base=302020 data=");
  for (i = 0; i < sizeof regs; ++i) hex(regs[i], 2);
  text("\r\n");
}

void video_init(void) BANKED
{
#else
#define snapshot(event, reason) ((void)0)
#define counters() ((void)0)
#define evidence() ((void)0)
void video_init(void) BANKED
{
#endif
#ifndef AUDIO_RELEASE
  // Same AVR 16550 configuration as the project's tested NEON diagnostics.
  UART_LCR = 0x83; UART_IER = 0; UART_DATA = 1;
  UART_LCR = 3; UART_IER = 0;       // 115200, 8N1, no UART interrupts
#ifdef AUDIO_BUS_DIAG
  UART_FCR = 7; video_hold = 1; // wait for explicit R; audio not started here
  video_track = 0xFFFF;
#ifdef FT_FIFO_READ5
#ifdef FT_FIFO_REPAIR
#ifdef FT_FIFO_LOOP
  text("AD:BUILD audio-direct-mode2-loop-v1\r\n");
#else
  text("AD:BUILD audio-direct-mode2-repair1-v1\r\n");
#endif
#else
  text("AD:BUILD audio-direct-retry5-v1\r\n");
#endif
#elif defined(FT_READ_AB)
  text("AD:BUILD audio-read-ab-v1\r\n");
#elif defined(AUDIO_FPGA_ONLY)
  text("AD:BUILD audio-fpga-only-v1\r\n");
#elif defined(FT_FIFO_VERIFY)
  text("AD:BUILD audio-fifo-verify-v2\r\n");
#else
  text("AD:BUILD audio-bus-diag-v1\r\n");
#endif
#endif
  checked = reported = ticks; bad = recovering = 0;
  text("AV:BUILD bus-fence-20261204\r\n");
  snapshot('B', 0);
#else
  video_hold = 0;                 // no external UART resume required
  video_track = 0xFFFF;
  checked = reported = ticks; bad = recovering = 0;
#endif
}

uint8_t video_check(void) BANKED
{
  uint8_t reason;
  if (spi_guard) return VIDEO_OK;
  if ((uint16_t)(ticks - checked) < 50) return VIDEO_OK;
  checked = ticks;
  reason = valid();
  if ((uint16_t)(ticks - reported) >= 500) {
    reported = ticks;
    snapshot('H', reason);         // also diagnoses HDMI loss with a healthy FT raster
    counters();
  }
  // A single bad SPI sample must not power-cycle the display.
  if (!reason) bad = 0;
  else if (++bad >= 2) { bad = 0; return reason; }
  return VIDEO_OK;
}

// Bounded swap confirmation, independent of the coprocessor FIFO. A running
// FRAMES counter by itself does not prove that the requested list was selected.
static uint8_t presented(void)
{
  uint8_t tries;
  for (tries = 0; tries < 3; ++tries) {
    if (!ft_wait_frame(ft_frames())) return 0;
    if (!ft_rd8(FT_REG_DLSWAP)) return !valid();
  }
  return 0;
}

static uint8_t probe(void)
{
  // Direct RAM_DL: no JPEG, fonts, RAM_G cache or coprocessor commands. Three
  // large RGB rectangles on grey make a surviving fragment distinguishable.
  static const uint32_t dl[] = {
    DL_CLEAR_COLOR_RGB(32,32,32), DL_CLEAR(1,1,1), DL_VERTEX_FORMAT(0),
    DL_BEGIN(FT_RECTS),
    DL_COLOR_RGB(220,32,32), DL_VERTEX2F(32,32), DL_VERTEX2F(208,448),
    DL_COLOR_RGB(32,220,32), DL_VERTEX2F(232,32), DL_VERTEX2F(408,448),
    DL_COLOR_RGB(32,32,220), DL_VERTEX2F(432,32), DL_VERTEX2F(608,448),
    DL_END(), DL_DISPLAY()
  };
  uint8_t i;
  ft_wrmem(FT_RAM_DL, dl, sizeof dl);
  for (i = 0; i < sizeof dl / sizeof dl[0]; ++i)
    if (ft_rd32(FT_RAM_DL + (uint16_t)i * 4) != dl[i]) return 0;
  ft_wr8(FT_REG_DLSWAP, 2);
  if (!presented()) return 0;
  TS_VCONFIG = VID_FT;
  // Keep the diagnostic frame visible briefly. Every wait remains bounded.
  for (i = 0; i < 12; ++i)
    if (!ft_wait_frame(ft_frames())) return 0;
  if (valid()) return 0;
  ++video_probes;
  snapshot('P', VIDEO_OK);
  return 1;
}

uint8_t video_ui_ready(uint8_t drawn) BANKED
{
  uint16_t dl;
  if (!drawn || !ft_sync()) goto failed;
  dl = ft_rd16(FT_REG_CMD_DL);
  if (!dl || dl > 0x2000 || (dl & 3) || dl != ft_rd16(FT_REG_CMD_DL) || !presented()) goto failed;
  recovering = 0;
  ++video_ui_commits;
  snapshot('U', VIDEO_OK);
  return 1;
failed:
  recovering = 1;
  snapshot('E', VIDEO_CONTENT);
  TS_VCONFIG = VID_NOGFX;
  return 0;
}

uint8_t video_restore(uint8_t reason) BANKED
{
#ifndef AUDIO_BUS_DIAG
  uint8_t ok;
#endif
  if (spi_guard) return VIDEO_FAILED;
#ifdef FT_FIFO_LOOP
  if (fifo_local()) {
    fifo_queue(reason);
    return VIDEO_FAILED;
  }
#endif
  snapshot('F', reason);           // two samples BEFORE any reset / register write
  snapshot('f', reason);
  evidence();
#ifdef AUDIO_BUS_DIAG
  /* Non-local/startup failures remain sticky even in release. The FIFO loop
   * above may recover only with verified local ownership, never a lost grant.
   * Release only here, when ZX still owns the bus. */
  spi_guard = SPI_FROZEN;
  SPI_CTRL = 0x82;
  text("AV:DIAG-STOP first-video-fault\r\n");
  return VIDEO_FAILED;
#else
  // Do not blank an already healthy display because of a transient read or a
  // raster stall that ended before we got here. Require fresh frame progress
  // AND valid video registers on both sides of that bounded wait.
  if (reason < VIDEO_PROBE && !recovering && !valid() && ft_wait_frame(ft_frames()) && !valid()) {
    ++video_cancels;
    snapshot('A', reason);
    checked = ticks; bad = 0;
    return VIDEO_ALIVE;
  }
  ++video_restarts;
  recovering = 1;                 // a failed attempt still requires reloading RAM_G assets
  // The TS output and its interrupts remain available during clock startup.
  TS_VCONFIG = VID_NOGFX;
  TS_INTMASK = 1;
  ft_spin_off(); ft_drop();
  ok = ft_init(FT_640X480_60);
  if (ok) ok = !valid() && ft_wait_frame(ft_frames());
  snapshot(ok ? 'R' : 'E', reason);
  if (ok && !probe()) {
    snapshot('E', VIDEO_PROBE);
    TS_VCONFIG = VID_NOGFX;
    ok = 0;
  }
  checked = ticks; bad = 0;
  // Keep recovering set until UI resources, FIFO completion and swap are
  // confirmed by video_ui_ready(). P/R do NOT prove correct physical pixels.
  return ok;
#endif
}

#ifdef FT_FIFO_REPAIR
#ifdef FT_FIFO_LOOP
// Only a locally owned, fully initialized bus may enter this recovery loop.
// GRANTED/FROZEN is never converted to REPAIR, even after a late ACK.
static uint8_t fifo_local(void)
{
  return video_fifo_ready && !handoff_diag.failures &&
         (!handoff_diag.phase || handoff_diag.phase == 4) &&
         handoff_diag.calls == handoff_diag.grants &&
         handoff_diag.grants == handoff_diag.acks && !handoff_diag.result;
}

static void fifo_queue(uint8_t reason)
{
  (void)reason;                  // used only in diagnostic messages
  text(video_fifo_state == 2 ? "AV:REC-RETRY why=" : "AV:REC-PENDING why=");
  hex(reason, 2); text("\r\n");
  snapshot('D', reason); snapshot('d', reason); evidence();
  ++ft_faults;                   // discard this partial frame; no recursive reset
  checked = fifo_wait_tick = ticks;
  fifo_wait_budget = 0xFFFF;     // fallback if TS IRQ/ticks stop
  video_fifo_state = 1;
  spi_guard = SPI_REPAIR;        // keep local ownership; no #82 release
}
#endif

void video_fifo_fault(void) BANKED
{
  if (spi_guard) return;
#ifdef FT_FIFO_LOOP
  (void)video_restore(VIDEO_CONTENT); // every separate fault; no lifetime limit
#else
  // One recovery per diagnostic launch. A new failure, including one during
  // repair/redraw, keeps the normal sticky latch and releases the bus.
  if (!video_fifo_ready || video_fifo_attempts || video_fifo_state || handoff_diag.failures ||
      (handoff_diag.phase && handoff_diag.phase != 4) ||
      handoff_diag.calls != handoff_diag.grants ||
      handoff_diag.grants != handoff_diag.acks || handoff_diag.result) {
    (void)video_restore(VIDEO_CONTENT);
    return;
  }
  text("AV:REC-PENDING fifo5\r\n");
  snapshot('D', VIDEO_CONTENT); snapshot('d', VIDEO_CONTENT); evidence();
  ++ft_faults;                   // invalidate cached fragments and the partial frame
  video_fifo_state = 1;
  spi_guard = SPI_REPAIR;        // all SPI users blocked; ZX has NOT released its bus
#endif
}

uint8_t video_fifo_begin(void) BANKED
{
  if (video_fifo_state != 1 || spi_guard != SPI_REPAIR
#ifndef FT_FIFO_LOOP
      || video_fifo_attempts
#endif
      )
    return 0;                   // cannot clear GRANTED/FROZEN
#ifdef FT_FIFO_LOOP
  if (!fifo_local() || video_hold) return 0;
  // Do not hammer FT in a tight loop. A live TS tick enforces >=1 second;
  // lost interrupts still permit a bounded, slow retry via the poll budget.
  if ((uint16_t)(ticks - checked) < 50) {
    if (ticks != fifo_wait_tick) {
      fifo_wait_tick = ticks; fifo_wait_budget = 0xFFFF;
    }
    if (--fifo_wait_budget) return 0;
  }
#endif
  ++video_fifo_attempts;
  video_fifo_state = 2;
  spi_guard = SPI_ZX;            // local quarantine only, never an ESP reclaim
  ft_spin_off(); ft_drop();
#ifdef FT_FIFO_LOOP
  text("AV:REC-BEGIN fifo-reset attempt="); hex(video_fifo_attempts, 4); text("\r\n");
  // A prior interrupted attempt can legitimately leave CPURESET=1.
  // Check identity first, then verify every reset step, then video registers.
  if (ft_rd8(FT_REG_ID) != FT_ID || !ft_fifo_restart() || valid()) {
#else
  text("AV:REC-BEGIN fifo-reset attempt=01\r\n");
  if (valid() || !ft_fifo_restart()) {
#endif
    (void)video_restore(VIDEO_CONTENT);
    return 0;
  }
  ft_retry_streak = 0;
  return 1;
}

uint8_t video_fifo_finish(uint8_t drawn) BANKED
{
  uint16_t dl;
  if (spi_guard || video_fifo_state != 2) return 0;
  if (!drawn || !ft_sync() || spi_guard || !presented() || valid() ||
      !ft_wait_frame(ft_frames())) {
    (void)video_restore(VIDEO_CONTENT);
    return 0;
  }
  dl = ft_rd16(FT_REG_CMD_DL);
  if (!dl || dl > 0x2000 || (dl & 3) || dl != ft_rd16(FT_REG_CMD_DL)) {
    (void)video_restore(VIDEO_CONTENT);
    return 0;
  }
  ++video_fifo_done;
  video_fifo_state = 0;
  checked = ticks; bad = 0;
  text("AV:REC-OK full-ui\r\n");
  snapshot('U', VIDEO_OK);
  return 1;
}
#endif
