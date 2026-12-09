# CLAUDE.md

This file provides guidance to Claude Code (claude.ai/code) when working with code in this repository.

## Overview

An Audius client for TS-Conf: SPG, UI on the FT812, network and sound on the ESP32-S3 (ZiFi32,
the Korochinskiy firmware shipped in karabas-go `firmware/esp32-s3`). The plan, the API facts
(Ф0) and what the ESP firmware gives are in `docs/PLAN.md`; keep it current.

## Build and layout

- `make` -> `build/audius.spg` (SDCC 4.2 `sdcc` / `sdasz80`, Python 3 tools) with `REL_FLAGS`, the
  release set of Alex Korochinskiy's `tools/build_bus_diag.py` (AUDIO_BUS_DIAG AUDIO_RELEASE
  FT_FIFO_VERIFY / READ5 / REPAIR / LOOP: only this set is tested); `make release` = the same code by
  `tools/build.py` (+ manifest.json); `make test` = host tests (`tests/host/test_*.c` with gcc,
  `tests/test_*.py`), seconds; `make ztest` = his tests of the linked Z80 code (Python `z80`, models
  of the FT812 / ESP); `make emu` = the spg in unreal-ng TSL-VDAC2, headless (emu-shot) ->
  `build/emu.png`; `tools/emu_dbg.py` = the same plus WebAPI calls (`get:/registers`,
  `get:/memory/read/<addr>?length=n`) for debugging. unreal-ng faults its coprocessor on most frames
  with custom-font text (1.4.0 too) and `dlcache.c` never swaps a frame with a fault (any flags), so
  since 1.5.0 the emulator shows the first screens only (the list, before Enter); swapping such frames
  anyway shows garbage. UI frames are checked on the board until unreal-ng is fixed.
- `res/AUDIUS.ELF`: the cover ELF of the ESP (`esp-asset/`), kept built; `make elf ESP_TC=...` needs
  Xtensa GCC 14.2.0 (the same bytes, sha a728fb61; 15.2 of IDF 6.1 gives another module).
- Memory map (`src/bank.h`, `src/crt0.s`, from karabas-gopher): window 0 = page #20: common code
  #0100-#1FFF + data and stack #2000-#3FFF; windows 1 + 2 = code bank n (pages #30 + 2n, #31 + 2n,
  `BANKED` calls); window 3 = buffers (`PAGE3`, the pages in `src/ts.h`: JSON, tracks, hosts, the ELF in #50, the
  JPEG cache #A0-#DF; the fonts in their pages until they are copied into RAM_G at the start, font14 in #A1-#A3). `tools/ihxsplit.py` checks the limits; the common code is small: no printf
  (`src/fmt.c`). Data + stack share 8 KB (data 7.1 KB in 1.5.0, stack room 1 KB, `l__DATA` of the map): big buffers go
  in pages.
- `src/ft.c`: own FT812 driver (SPI #77 = 7 / 3, #57; `spi_out` / `spi_in` OTIR / INIR in crt0.s),
  the coprocessor list goes into the RAM_CMD ring. Do not use the coprocessor widgets
  (CMD_BUTTON, CMD_PROGRESS, ...): they stop the FT812 of unreal-ng; draw controls with rectangles
  and text.
- `src/kbd*.c`: the PS/2 key buffer of the core (from karabas-gopher, host-tested).
- `src/zifi32.c` (bank 2): the ZiFi32 protocol; `src/json.c` + `src/jsrun.s` + `src/audius.c`: the
  streaming parser (host tests `tests/test_audius.py`; `make emujson [JSON=file]` = on the Z80 in
  unreal-ng); `src/net.c`: fetch + parse, covers. `src/config.c` + `src/sd.c` + `src/fatfs` (bank 3):
  the Wi-Fi of `/zifi/gopher.ini` (the ESP has no autoconnect; F12 may restart it).
- API base `discoveryprovider.audius.co`: api.audius.co (GTS chain) does not open on the ZiFi32.
- FT812 640x480 at 56 / 2 MHz, 888 x 525 (31.5 kHz, 60 Hz): the 24 MHz modes (48 / 2, the old
  firmware boot menu) give no picture through the HDMI of TS-Conf; 28 and 32 MHz work. `ft_init`
  starts the clock with pauses and checks REG_CLOCK against the TS-Conf frames (as the firmware).
  800x600 at 40 / 1 drops lines of text, 80 / 2 is out of spec.
- UI: `src/ui.c` (bank 1, UTF-8 strings converted by `tools/cpsrc.py`), fonts `src/font.c` +
  `res/font*.bin` (`make fonts`), code page `tools/codepage.py`. Multi-word coprocessor commands
  start with `ft_cmd` (never sent in parts). unreal-ng faults on custom-font CMD_TEXT; the real
  FT812 does not. A constant string of bank 1 must be copied to RAM before a bank 2 call.
- Speed: text costs the Z80 ~0.3 ms a character (SDCC); never build words with uint32_t shifts
  (`ft_c2`, `ft_v2f`, `ft_cstr` work by halves / bytes). Parts that rarely change go through
  `dlc_begin` / `dlc_end` of dlcache.c (drawn once, kept in RAM_G at 0xE0000, CMD_APPEND); their key
  must cover everything they show. The playing screen runs at ~29 draws a second.
- Covers: only the 480x480 of the track played (`cover_job`), on the playing screen and in the panel;
  the list rows have none (a fetch blocked the keys for seconds). The thumbnail cache of net.c is unused.
  On the firmware 2026.12.06-ft the JPEG stays in an ESP object (`esp_owned` slot) and the ELF loaded
  at the start (`zf_asset_init`) decodes it and writes RAM_G itself (`zf_asset_cover`: RUN_FUNC3_API,
  status 6 + generation, F2 grant, `#77 = #82` hands the bus over, bit 7 = the ESP_CS latch of the
  TS-Conf core, then `#77 = 2`). `spi_guard` (spi_guard.h) stops every #77 user (FT, ESP, SD) while
  the bus is away; a lost handover = SPI_FROZEN for good (the ESP may still hold the bus).
- `ft.c` (release flags): every RAM_CMD write and REG_CMD_WRITE read back (16-byte IRQ-masked slices,
  up to five reads); a mismatch, a fault or a stall = SPI_REPAIR: `video.c` resets the coprocessor
  and the UI draws the whole frame again, once a second until it holds (keys wait meanwhile).
  `dlcache.c` (the kept DL parts) never swaps a frame with a fault. `video.c` checks the video
  registers each second; F5 restarts the picture.
- Long waits call `ft_busy()` (the spinner, REG_MACRO_0/1).
- No `__critical` (SDCC saves IFF by LD A,I: an interrupt during it leaves them off for good, the
  frames stop): IRQ_OFF / IRQ_ON of `src/ts.h`; `tests/test_irq.py` checks it.
- Board checks: `AUDIUS.SPG` on SD2 by `kg_board.py sd --sd2`, run from WC (hwq ticket).

## Rules

- One branch and one PR per phase of the plan.
- UI frames: shown to the user and approved before the merge.
- Emulator checks with emu-shot (unreal-ng), never on the user display.
- The ESP firmware: 1.5 knows 2026.12.06-ft (Korochinskiy; its API / feature versions are the old
  ones) by VFS_SERVER_STATE 0x2E = READY (older: 0x80): only then the cover ELF and AUDIO_GET_VIS
  during a GET (the command byte alone, STATUS kept). An older firmware runs a command sent during a
  GET (set_status(BUSY) frees its gate) and its STATUS replaces the GET's. v1.0 / 1.1 run on the shipped one unchanged; 1.2 uses AUDIO_URL_FILE (0x9A,
  HTTP ranges, seek; branch `karabas/http-range` of the Korochinskiy firmware) and falls back to
  AUDIO_URL without seek when the ESP answers "no such command"; 1.3 polls AUDIO_GET_VIS (0x9B, PR #9)
  for the spectrum and shows none on an older firmware. Read LENGTH / POS (0x31 / 0x35)
  only after 0x9A was taken: an older firmware has other data there.
- 1.6 async HTTP (firmware 2026.12.08-xm-duration, his `main` c056ba8): `zf_detect` probes HTTP_ASYNC_INFO 0x33 (R_STR = 1);
  then `zf_get_start` / `zf_get_poll` use START / POLL / CANCEL 0x30-0x32, STATUS stays free and
  `zf_busy()` is 0. Only the background jobs of net.c use it; `zf_http_get` (lists) is still the
  synchronous HTTP_GET. Every other firmware keeps the HTTP_GET path (`tools/test_http_async.py`).
- Stream URLs of Audius are signed: resolve them at play time (`/v1/tracks/{id}/stream`).
- Sibling projects to reuse: `../ftview-wmf` (C / SDCC, FT812 SDK, Z80 test model),
  `../espplay-wmf` (ESP audio protocol).
