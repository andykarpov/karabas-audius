#pragma once
#include "bank.h"
#include <stdint.h>

enum { VIDEO_OK, VIDEO_LINK, VIDEO_TIMING, VIDEO_STALLED, VIDEO_CPU, VIDEO_PROBE, VIDEO_CONTENT, VIDEO_MANUAL };
enum { VIDEO_FAILED, VIDEO_RESTORED, VIDEO_ALIVE };
void video_init(void) BANKED;
void video_handoff(void) BANKED; // UART-only; legal even while SPI is high-Z
uint8_t video_bus_hold(void) BANKED; // no reclaim, including after a late ACK
#ifdef AUDIO_BUS_DIAG
uint8_t video_remote(void) BANKED;
extern uint8_t video_hold;
extern uint8_t video_audio, video_cover;
extern uint16_t video_track;
#endif
#ifdef AUDIO_FPGA_ONLY
extern uint32_t ft_verified_bytes;
extern uint16_t ft_verified_batches, video_zx_covers;
#endif
#ifdef FT_FIFO_VERIFY
typedef struct {
  uint32_t address;
  uint16_t old_wp, next_wp;
  uint8_t kind, size;             // 1=unpublished payload, 2=WP after publication
  uint8_t expected[16], first[16], second[16]; // retain >=1 KB stack reserve
} ft_fifo_diag_t;
extern ft_fifo_diag_t ft_fifo_diag;
void video_fifo_mismatch(void) BANKED; // UART-only evidence, never repair RAM
#ifdef FT_FIFO_READ5
extern uint16_t ft_retry_events, ft_retry_recovered, ft_retry_stops;
extern uint8_t ft_retry_streak, ft_retry_peak;
uint8_t video_fifo_retry5(void) BANKED; // first matching reread accepts; five bad reads stop
#ifdef FT_FIFO_REPAIR
extern uint8_t video_fifo_state, video_fifo_ready;
#ifdef FT_FIFO_LOOP
extern uint16_t video_fifo_attempts, video_fifo_done;
#else
extern uint8_t video_fifo_attempts, video_fifo_done;
#endif
void video_fifo_fault(void) BANKED; // evidence first, quarantine or sticky stop
uint8_t video_fifo_begin(void) BANKED; // only SPI_REPAIR -> local ZX owner
uint8_t video_fifo_finish(uint8_t drawn) BANKED; // complete fresh UI, then confirm
#endif
#endif
#endif
uint8_t video_check(void) BANKED;
uint8_t video_restore(uint8_t reason) BANKED;
uint8_t video_ui_ready(uint8_t drawn) BANKED; // confirm FIFO execution + UI swap after restore
extern uint16_t video_restarts;
extern uint16_t video_cancels;
extern uint16_t video_probes, video_ui_commits;
