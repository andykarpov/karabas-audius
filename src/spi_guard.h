#pragma once
#include <stdint.h>

/* Shared by ALL three users of port #77, including SD. Nonzero forbids SPI
 * transactions, even recovery. Only a normal completion ACK clears GRANTED.
 * FAULT is deliberately sticky: a late ACK is evidence, not permission to
 * resume an abandoned command. Reinitialization requires an explicit restart. */
enum { SPI_ZX, SPI_GRANTED, SPI_FROZEN };
#ifdef FT_FIFO_REPAIR
/* Local quarantine: ZX still owns the bus; no #82 release was performed.
 * Only the UI's bounded FIFO repair entry may clear this distinct state.
 * Never use it to clear GRANTED/FROZEN or reclaim from ESP. */
enum { SPI_REPAIR = 3 };
#endif
extern uint8_t spi_guard;
typedef struct {
  uint32_t generation;
  int32_t result;
  uint16_t calls, grants, acks, failures, started, elapsed;
  uint8_t phase; /* 1 decode/wait grant, 2 wait ACK, 3 wait result, 4 done */
} handoff_diag_t;
extern handoff_diag_t handoff_diag;
