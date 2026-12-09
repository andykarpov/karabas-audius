# karabas-audius: plan

An [Audius](https://audius.co) client for TS-Conf: an SPG application, the UI on the FT812
(covers by its JPEG decoder), the network and the sound on the ESP32-S3 (ZiFi32). Boards: Karabas
Mini G (ESP32 on the SPI of TS-Conf + FT812); ZX Evolution with ZiFi32 and VDAC2 should work too.
Karabas Go / Mini: no ESP on the TS-Conf SPI in their tops.

One branch and one PR per phase. UI frames need the yes of the user before the merge.

## Ф0: API check (done 2026-11-29, curl from a PC)

- `GET https://api.audius.co/v1/tracks/trending?limit=N&app_name=karabas-audius` and
  `/v1/tracks/search?query=...`: JSON without a key (also without `app_name`). Big: 13 KB for 2
  tracks, 64 KB for 10 (every track carries the user, the artwork mirrors, rights, ...). UTF-8 with
  emoji in the titles.
- Fields used: `id` (short string, e.g. `M2l69g9`), `title`, `duration` (s), `genre`,
  `user.name` / `user.handle`, `artwork` (`150x150` / `480x480` / `1000x1000` URLs, can be null),
  `is_streamable`, `is_stream_gated`, `is_available`, `access`, `permalink`.
- `GET /v1/tracks/{id}/stream?app_name=...`: 302 (Location 523 chars) -> content node 307
  (460 chars, Cloudflare R2) -> `206` with `Range`, `audio/mpeg`, ID3v2.4, **MP3 320 kbit/s
  48 kHz stereo** (every track tried; no lower bit rate seen). The stream URL in the JSON is signed
  with a timestamp: resolve at play time through `/stream`, never cache it.
- Artwork: baseline JPEG (150x150 ~5 KB, 480x480 31 KB): the FT812 `CMD_LOADIMAGE` takes it.

## The ESP firmware we ship (Korochinskiy main, karabas-go `firmware/esp32-s3`)

What v1 uses without a change of the ESP:
- `SET_URL` (0x18) + `HTTP_GET`: HTTP(S) GET into a memory object (up to 2 MB, PSRAM) that the
  host reads over SPI: the JSON and the covers.
- `AUDIO_URL` (0x98): the radio path of `audio_radio.cpp`: HTTPS, 5 redirects, URL up to 1023,
  header buffer 2048, MP3 by Content-Type, resampled to 44.1 kHz, 48 KB pre-buffer, PLAYED counter,
  PAUSE / VOLUME / STOP.
- Not fit for tracks: a finished stream is opened again (reconnect 1..16 s): the host stops it by
  `duration` / PLAYED; no seek (no Range); 48 KB = 1.2 s of 320 kbit/s.

The ESP change for seek (Ф8, 2026-11-30): `AUDIO_URL_FILE` (0x9A) of the branch
`karabas/http-range` (Korochinskiy firmware, PR in Russian; tslabs later): the radio task reads the
file with `Range: bytes=<off>-`; 206 = ranges (SEEKABLE), 200 = no seek; the end of the body = END
-> ENDED (no reconnect); a dropped connection goes on from the next byte; `AUDIO_FLUSH` with
DATA_OFFSET = a new request from that byte; the URL after the redirects is kept for the seeks of the
track (403 / 404 / 410 there = the original once more); LENGTH 0x31, POS 0x35, flag FILE 0x20;
64 KB pre-buffer (not at the end of the file). Host test `test/radio_host` (a model of a server).
Watch the app size (1,893,424 B of 0x1F0000).

The release 2026.12.06-ft of Korochinskiy (his `main` 828aa37, built by his `tools/build_release.py`;
karabas-go ships our build of it: the same code, 1,887,200 B): our PRs #1-#8 merged (#1 by hand,
a140460), the code of #9
(still open), and his own: AUDIO_GET_VIS during an HTTP_GET (a write of the command byte alone; the
ISR answers into the VIS registers and leaves STATUS, admitted only while `active_command` is
HTTP_GET and STATUS is BUSY), `ElfServices::ft_ramg_write` (an ELF writes RAM_G over the bus handed
over by the Z80, dual SPI ~26.67 MHz, the late F2 grant of Doom; needs DOOM_SD_DIRECT), AP_CONNECT
without an SSID = the saved network, SMB / VFS (VFS_SERVER_STATE 0x2E), logs errors only, Wi-Fi IRAM
options off (internal RAM for the ELF services). API / feature versions unchanged: the SPG knows it by
0x2E (READY; older: ESP_ERR_INV_COMMAND). His repository no longer has the host tests (`test/`).
Found while reading the older one (fd81db4): `set_status(ESP_ST_BUSY)` clears `is_busy`, so a command
sent during a GET is run and its STATUS replaces the GET's (1.4.0 said "dropped"; it sent none).

The firmware 2026.12.08-xm-duration of Korochinskiy (his `main` c056ba8: async HTTP 28a86cb, the
duration of streamed tracker modules c056ba8; his `firmware/` holds 2026.12.07-smb-abi1 of 9e58954,
without it, so we build it by his `tools/build_release.py`, `doc/http-async.md` there): an HTTP worker
of its own, HTTP_ASYNC_INFO (0x33: R_STR = 1 for version 1), START
(0x30, the URL of SET_URL, copied), POLL (0x31: R_STR 1 busy, 2 done with DATA_SIZE / HANDLE as
HTTP_GET, 3 failed with the error at 0x0C), CANCEL (0x32). The job keeps its own state and answer,
not STATUS: the other commands run meanwhile. START, POLL and CANCEL are run by the helper task
(after a running HTTP_GET or RUN_FUNC3_API); one job, START while it runs or is being cancelled =
0x81; a cancelled job stays CANCELLING until its blocking socket call returns (up to 30 s); a POLL
after CANCEL may give state 3 with the code 1 (READY). Errors 0x81 URL / busy, 0xA0 memory, 0xB2
connection / 120 s, 0xB3 HTTP code, 0xB4 body. 2026.12.06-ft (828aa37) has no such commands
(0x30-0x33 are registers there): ESP_ERR_INV_COMMAND.

## Phases

- **Ф1 skeleton** (done, branch f1-skeleton): the frame of karabas-gopher (crt0, banks, mkspg,
  ihxsplit, PS/2 keyboard of the core, emu-shot), SDCC 4.2, no tslabs SDK libraries: an own FT812
  driver `src/ft.c` (host commands, the mode table of ft812sdk, the coprocessor list into the
  RAM_CMD ring). FT812 800x600 @60 (40 MHz pixel clock), VConfig bit 2 = the FT812 picture. In
  unreal-ng (TSL-VDAC2): text (ROM fonts), gradient, rectangles with round corners, CMD_LOADIMAGE
  of a 150x150 baseline JPEG; **CMD_BUTTON and CMD_PROGRESS stop its coprocessor (REG_CMD_READ =
  #FFF)**: the UI draws its own controls (rectangles + text), which it wants anyway. Board
  2026-11-29 (Mini G, SD2, from WC): the frame, the JPEG, keys a / Enter / Up all as in the
  emulator. The Z80 frame interrupt runs at ~0.81 of the FT812 frames (the TS-Conf frame, ~48.7 Hz,
  against 60 Hz): pace the UI by REG_FRAMES, not by the Z80 ticks. printf is too big for the common code (3 KB): `src/fmt.c`.
- **Ф2 ESP client + JSON** (done, branch f2-esp-json): `src/zifi32.c` (from karabas-gopher: GET_VER,
  NETSTATE, GET_IP, AP_NAME / AP_PWD / AP_CONNECT, SET_URL + HTTP_GET, READ_OBJECT by 16 KB,
  DELETE_OBJECT); `src/json.c` a streaming scanner with key paths that skips unwanted values whole
  (hot loops in asm, `src/jsrun.s`); `src/audius.c` 512-byte track records; host tests against
  Python json (synthetic and saved responses, random pieces); `make emujson` runs the parser on
  the Z80 in unreal-ng with a JSON in SPG pages. Board 2026-11-29 (Mini G, ZiFi32 939d224):
  - **No Wi-Fi autoconnect in the ESP**, and F12 (TS-BIOS flag) may restart it: every start reads
    `/zifi/gopher.ini` `[zifi32] ssid / password / autoconnect` (else `/zifi/ZIFI.INI`) on SD1,
    then SD2 (#77 = #01 / #0B), and joins (`src/config.c`, SD + FatFs read only + ini of gopher,
    bank 3). Joined on the bench from SD1.
  - **api.audius.co does not open** (HTTP_GET #B2; https://example.com does, http://api.audius.co
    answers #B3 = redirect): its chain is Google Trust Services (WE1, GTS Root R4 cross-signed by
    GlobalSign Root CA). `discoveryprovider.audius.co` serves the same API with Let's Encrypt:
    `API_BASE`. Content nodes (covers, streams) are Let's Encrypt too; the R2 hop of a stream: check
    in Ф4.
  - Trending 20 (135 KB): 7..14 s in all; the Z80 parse 2.3 s (unreal-ng), the rest is the ESP
    GET (~12 KB/s on the bench: 939d224 keeps the modem sleep of the IDF, newer sources of
    Korochinskiy set WIFI_PS_NONE in wifi.cpp).
  - Cover 150x150 by CMD_LOADIMAGE: ok.
  - **FT812 mode**: 800x600 from 8 MHz x 5 / 1 (sysclk = pixel clock 40 MHz) left lines of a text
    list out; x10 / 2 (80 MHz, ft812sdk mode 4) draws them all.
  - Speed to do (Ф3 / Ф6): pages of 10 tracks (offset), a newer ESP firmware (PS off), key handling
    of the parser in asm.
- **Ф3 UI** (done, branch f3-ui; the look approved by the user 2026-11-29): 640x480 at 56 / 2 MHz
  (28 MHz, 888 x 525 since 2026-11-30: no picture at 24 MHz on a monitor through the
  HDMI of TS-Conf; the boot menu modes of the firmware; 800x600 at 80 MHz is out of the FT812 spec, at 40 / 1 it
  drops lines of text). Fonts: Noto Sans 16 / 20 / 28 bold (+ DejaVu for missing glyphs) as L4
  bitmaps (`tools/mkfont.py`, `res/FONTS.md` licences) in a code page of CP1125 letters +
  typography (`tools/codepage.py`); two FT812 handles per size, both CMD_SETFONT2 with first
  character 0 (the high font has code c in cell c - 128, #80 in cell #7F); text in runs
  (`src/font.c`); UTF-8 -> code page `src/cp.c`; ui.c strings converted at the build
  (`tools/cpsrc.py`). Screens in bank 1: browse (8 rows, panel with the 150 cover, player bar),
  playing (480 cover at half size, bilinear), loading / no Wi-Fi / error / no cover states. Board
  2026-11-29: the frames as in the emulator, no coprocessor fault (unreal-ng faults on custom font
  CMD_TEXT nearly every frame: ft_idle resets the coprocessor), DL up to 5 KB, covers load (one
  failed once), the spinner turns while the Z80 waits (MACRO(0/1) moved through REG_MACRO_0/1 by
  `ft_busy` in the ESP wait loops). **Playback through `/v1/tracks/{id}/stream` does not start**:
  the ESP radio stays connecting (flags #18): the 307 goes to `*.r2.cloudflarestorage.com`, the
  same Google Trust / GlobalSign chain as api.audius.co. The `stream.url` of the track JSON and most
  mirrors serve the file directly (206) with Let's Encrypt: Ф4 takes it.
- **Ф4 playback** (done, branch f4-play): right before playing, the track is fetched again
  (`/tracks?id=`: the same "data" array) and its signed `stream.url` (~510 bytes: the scanner
  has a long-value capture, `JS_LONG`) or a mirror with the same path goes to AUDIO_URL
  (`net_stream`, `net_source`). A source is dropped on an ESP error or with no data in 20 s (8 s
  was too short: the sources were restarted one after the other and nothing was heard). The end
  of a track by PLAYED / RATE -> the next one; Space = AUDIO_PAUSE, +/- = AUDIO_VOLUME, S = stop,
  Left / Right = track. Board 2026-11-29: plays (the user heard it on the DAC), pause stops the
  time; the sound starts ~30 s after Enter on the bench (the ESP GET of the track ~7 s at
  ~12 KB/s, the connect, the 48 KB pre-buffer); some cover hosts (val010.open-audio-validator.com)
  give #B2: the big cover is loaded after the stream now.
- **Ф5 covers** (done, board check 2026-11-30): 150x150 covers in the rows of the list and in the
  panel, 480x480 on the playing screen.
  - Hosts: the host of `artwork.150x150` and the hosts of `artwork.mirrors` (19 of 20 trending tracks
    had a Let's Encrypt host among them) go to a host table (`src/hosts.c`, page #48), the record keeps
    their indexes. A host that gave a file is tried first, one that failed to open twice is left out
    (a 4xx / 5xx says nothing of the host: that node lacks the file). The stream sources use the same
    table (the failing ones last, not left out).
  - The JPEGs are cached in pages: 32 slots of one page for 150x150 (2-11 KB seen), 4 of 8 pages
    for 480x480 (12-78 KB seen; the old 64 KB buffer was too small for some), the least recently
    used slot is reused, keyed by the track id (R keeps them).
  - RAM_G: the browse screen has the covers of its 8 rows (track i in slot i & 7), the playing screen
    the 480x480 one, in the same area below the fonts; Tab decodes them again from the cache (about
    0.5 s a cover). A fetch takes 3-6 s on the bench and the keys wait: the cursor's cover after 20
    quiet frames, the other rows' after 40; covers in the cache at once.
  - The ZiFi32 firmware of karabas-go #82 opens the Google Trust Services hosts (GTS Root R4 cross-signed
    by GlobalSign R1; Korochinskiy PR #6); the mirrors help with the older one.
  - Found on the way: the JSON parser took the closing quote of a value that filled its buffer at a
    piece boundary as a byte with no room (the next fields of the track were lost).
- **Ф6 more of Audius** (done, board check 2026-11-30): all without a key on discoveryprovider:
  `/tracks/trending?time=week|month|allTime[&genre=]`, `/tracks/search?query=` (UTF-8, Cyrillic ok),
  `/users/{user.id}/tracks`, `offset` for the next pages. Playlists left out (10 trending = 405 KB).
  - Tabs F1 / F2 / F3: trending (T = period), search (a field: the letters type, Ins = Russian /
    Latin, Enter = search, Down = the list), genres (51 names of Audius, Enter = its trending). A =
    the tracks of the artist of the cursor (Esc back). Each view has a title row and 7 rows.
  - 4 lists kept at once (pages #90-#9F, record = list * 128 + i), the next 20 tracks come when the
    cursor reaches the end of a list. The player keeps the record of its track and plays on through
    its list while another is shown; when that list is fetched again the record is copied to page
    #A0 and plays to its end.
  - The player is polled by time (it missed its frames while a cover was fetched).
  - **ZiFi32**: while the stream played, no other connection opened (esp-tls select() timeout, HTTP_GET
    #B2): the TCP window is 16 segments and the firmware had 16 Wi-Fi dynamic RX buffers, all held by
    the slowly read stream. 32 buffers (the ESP-IDF default): lists and covers load while it plays
    (board, ESP log clean). Korochinskiy PR, karabas-go release on the user's go.
- **Ф7 release 1.0**: board check (Mini G), README en / ru, GitHub release v1.0.0
  (`karabas_audius.spg`), karabas-go `software/karabas_audius.spg` + `docs/howto.md`.
  - Audius API Terms (PDF of https://audius.co/legal/api-terms, last updated 2 July 2025) read:
    no API key or registration is required by them, no rate limits stated, no brand rules; content
    may be cached for the session only (our covers live in RAM until the app ends); the users must
    be given the API Terms and the Privacy Policy (the READMEs link them); no AI training, no
    scraping. The README says the client is unofficial and not affiliated with Audius.
  - The D key (diagnostic line) stays, documented.
  - The Wi-Fi join: AP_CONNECT ends before the address comes (about 11 s after the ESP reset that
    every core start makes): the state is polled up to 20 s ("Подключаюсь к Wi-Fi…"); a failed join
    says so with the network name and R (it said "no Wi-Fi settings" before).
  - Board 2026-11-30 (1.0.0, cold start after a core load): join, list, playback, search during
    playback with covers.
- **1.0.1** (2026-11-30): FT812 640x480 at 28 MHz (888 x 525): a monitor showed nothing at 24 MHz
  through the HDMI of TS-Conf (checked on Mini G: 24 no, 28 / 32 yes); the FT812 clock started
  with pauses and checked against the TS-Conf frames, as the firmware.
- **1.1.0** (2026-11-30, the look approved by the user): smaller fonts (header 20 / 16, rows 16 / 14:
  res/font14.bin, 9 rows), a dot for the cursor row, corners of 4, icons as FT812 edge strips, no
  "karabas" in the header; covers only for the track played (no row covers: the list never waits).

- **Ф8 seek, 1.2.0** (branch f8-seek; ESP PR Korochinskiy #8): Left / Right = 10 s, Shift = a minute, Home = the start, Ctrl + Left /
  Right = the track before / after (the arrows were the tracks before). The time of a key press
  shows at once; the keys gather for 20 frames, then one AUDIO_FLUSH (each one is a new HTTPS
  request). The byte = LENGTH * t / duration (MP3 320k CBR; `src/seek.c`, host test), PLAYED counts
  from the seek (elapsed = the seek time + PLAYED / RATE). The end of a track = ENDED of the ESP
  (not the duration any more); an error while it plays = "нет потока #C2". On an older ESP: the
  radio path as in 1.1, the seek buttons grey. Playing screen: |<  <<  (play)  >>  >|, "10 с" under
  the seek buttons, two hint lines. unreal-ng faults in the second hint line (the driver resets the
  coprocessor, the rest of the frame is dropped); check the real FT812 with D (dl).
  - Board 2026-11-30 (Mini G, ESP karabas/test-range 04f8b6d = http-range 8e257b4 + #6 + #7): the
    real FT812 draws both hint lines (dl 5596 of 8192, faults 0); +1 min, -10 s, four keys gathered
    into one seek, the end of a track -> the next one, a seek to 1 s before the end -> the next one,
    Ctrl + Left. A seek takes 2..6 s to the sound (a new HTTPS request + 64 KB).
  - Found on the board: `esp_http_client_get_url` drops the query: the seek went to the CDN link
    without its signature, 401 three times, #C2. Fixed in the ESP (the Location of the last redirect
    is kept; 401 as 403), the host test now drops the query as the IDF does.

- **Ф9 spectrum, 1.3.0** (branch f9-vis; ESP PR Korochinskiy #9, `AUDIO_GET_VIS` 0x9B, karabas-go
  firmware of 2026-12-02): 16 bars of 10 px (step 15) under the cover, 72 px = -48 .. 0 dB, solid
  accent, white caps held 30 frames; polled once a frame only while the playing screen shows the
  track that plays (the ESP stops its analysis 1 s after the last poll); an older firmware: none.
  Levels logic `src/vis.c` (host test). The user dropped the gradient (stencil + CMD_GRADIENT) for
  solid bars. Board: rects with LINE_WIDTH under 1 px are drawn at half brightness by the FT812 (the
  bars were dull): 1 px for them; the other thin rects of the UI stay as approved.

- **1.3.1, the playing screen at ~29 frames a second** (branch draw-speed): the user found the bars
  slow and late. Measured on the board (FT REG_CLOCK per part of `draw()`): 5.6 draws a second, a
  draw ~154 ms, the text ~0.3..0.4 ms a character on the Z80 (the two key lines 50 ms, the title
  block 47 ms), and the bars fell per pass of the main loop (9x slower than meant). Fixes:
  `ft_cstr` / `ft_c2` / `ft_v2f` build the words by bytes and halves (a shift of a uint32_t is a
  loop in SDCC; -30 %); the parts that do not change (header, title block, controls, next + keys,
  the base lines of the bars) are drawn once, copied from RAM_DL to RAM_G (`CMD_MEMCPY`, 0xE0000,
  4 KB each) and appended (`CMD_APPEND`) while their key (a hash of what they show) stays; the
  bars step once per FT frame. Board: 29 draws a second (the full debug line D itself costs ~25 ms
  a draw: 32-bit divisions of `fmt_u32`). No Cyrillic in the ROM fonts of the FT812.

- **1.3.2, no frozen picture after a cut cover** (branch ft-stall): Alex Korochinskiy saw the
  picture stop for good while the music went on, at a track switch (FT812_FREEZE_FIX.patch: a
  watchdog on REG_CMD_READ in `send()` / `ft_idle()`, 2 s without progress = reset). Found in
  unreal-ng (`make emujson COVERS="c150.jpg cut480.jpg"`, a 480 cover cut to 2/3): CMD_LOADIMAGE of
  a cut JPEG waits for the rest and takes the next frames as image data, REG_CMD_READ comes to
  REG_CMD_WRITE every time, so the coprocessor looks idle and the watchdog never fires (in
  unreal-ng master and the patch alone froze for good; on the board, Mini G, master showed the top
  of the cut cover and went on: the chip swallowed frames until their bytes ended the JPEG). Fixes on top of the patch: `jpeg_ok` (SOI, EOI in the last 32 bytes)
  before a cover goes into the cache (else the next host) and before CMD_LOADIMAGE; `ft_sync` after
  the JPEG (a CMD_MEMWRITE of a marker to the last word of RAM_G: not written = the commands were
  swallowed, reset); the rest of the JPEG is not sent after a reset; a cover that fails is dropped
  from the cache; the stall time counts from the first `ft_idle` after a send (a stale time of a
  long net wait reset at once); `ticks` read in one instruction (by bytes it could tear at an INT:
  +256 ticks, a false reset). Board 2026-12-02 (Mini G): the cut cover with `jpeg_ok` off gave
  faults 1, cov #FD, the UI on (`ft_sync` caught the swallow on the real FT812); real covers: 10
  tracks in turn and 12 Ctrl+Right switches, every cover shown, faults 0. The freeze itself was not
  reproduced on the bench.

- **1.3.3, Ctrl+arrows without a long freeze** (branch switch-delay): the user found the UI stopped
  for long at a track switch until all was loaded, the cover too: `play()` ran the stream URL GET,
  the stream start and then the 480 cover GET + decode in one go, the keys waited in the buffer and
  each Ctrl+arrow was a full load in turn. Now Ctrl+arrows show the new track at once (title,
  placeholder, "connecting"), stop the old sound and fetch only after 0.6 s without another switch
  (`switch_wait`, as `seek_wait`); keys that came during a fetch also become one. The cover is
  fetched only once the sound plays (or failed): its GET held the start of the stream back.

- **1.4.0, the network while the UI runs** (branch net-jobs, with 1.3.3 that was not released):
  the ZiFi32 firmware drops every command while one runs (`is_busy` of spi_slave.cpp, only BREAK
  is looked at and it does not stop a GET) and a GET answers in R_HANDLE / R_SIZE: so one GET at a
  time in the background (`zf_get_start` / `zf_get_poll`), every other `zf_` call waits for it
  first and keeps its answer. `net.c` jobs NJ_STREAM (/tracks?id= -> stream) and NJ_COVER (the 480
  into the JPEG cache) keep their own id, path and hosts; a switch gives the job up (its GET still
  ends, no other host is tried, a stream answer is dropped). `ui.c`: P_RESOLVE while the URL is
  fetched; `net_sched` starts the stream, its cover once the sound came, then after 10 s of sound
  the stream URL and the cover of the next track (a URL fetched ahead is used for 25 min: a signed
  URL still gave 206 after 30 min, 2026-12-03; when none of its sources plays it is fetched again
  once). Stop / pause / volume / seek wait for a running GET; the player and the spectrum are not
  polled then: the time goes on by the frames, the bars fall as in silence (the user's choice;
  a firmware that answers AUDIO_GET_VIS during a GET would keep them). Board (Mini G, 2 frames a
  second): the UI never stopped; Ctrl+Right to the next track (fetched ahead) shown in 1.5 s,
  sound in ~5.5 s (13.5 in 1.3.3), cover from the cache; 4x Ctrl+Right: sound in ~9.5 s, cover in
  ~12.5 s (27 s in 1.3.3, with the UI stopped 1-4 s and 14-26 s).

- **1.5.0, the covers on the ESP, the checked picture** (branch ft-esp-covers): 1.4.0-ft.1 of Alex
  Korochinskiy (archive of 2026-12-06, his commit), tested by him on a ZX Evolution (a diagnostic
  build of the same policy played overnight; 253 FIFO recoveries, no failed handoff). The cover ELF
  (`esp-asset/`, ROM tjpgd of the ESP32-S3, 480x480 only) decodes the JPEG left in the ESP object and
  writes RAM_G (`zf_asset_cover`); every coprocessor list is read back before / after it is
  published (five reads, the first right one taken; else the FIFO reset and the whole frame drawn
  again, once a second, no limit); no frame with a fault is swapped; reads in IRQ-masked slices of
  16 bytes; REG_FRAMES read twice; waits bounded without interrupts; the video registers checked each
  second (`video.c`); F5 restarts the picture. Ours on top: `make` keeps `build/audius.spg` with his
  release flags (`make release` = his `tools/build.py`, the same pages), the ELF built in
  `res/AUDIUS.ELF` (GCC 14.2.0 only: the same bytes as his; 15.2 differs), the firmware probe 0x2E
  (the ELF and the sideband only on 2026.12.06-ft: on the older one the ELF loads but can not write
  RAM_G, and a command during a GET replaces its STATUS) with the 1.4.0 bars on an older one, the
  sideband only while STATUS is still BUSY (a GET that just failed would otherwise read READY: a few
  microseconds remain), `make ztest`. His SPG is rebuilt from the sources byte for byte (but the build
  time). unreal-ng faults its coprocessor on custom-font text (1.4.0 too: 25 -> 42 faults in the play
  test) and `dlcache.c` never swaps a frame with a fault (whatever the flags): the emulator shows the
  first screens only (the list before Enter; `dbg_draws` goes on, 24 in 10 s as 1.4.0, but no frame
  is shown; swapped anyway, the rest of a faulted frame is garbage). Board check (Mini G, TS-Conf
  26112801, 2026-12-06): on the older firmware the Z80 path (covers by CMD_LOADIMAGE, bars); on
  2026.12.06-ft the covers through the ELF (handoff counted: grant, ACK, rc 0), the bars alive
  through the GETs, F5; ~13 draws a second with D (the same on both firmwares; 29 was 1.3 without
  the FIFO checks). Found there: his `__critical` (read_slice_atomic, direct_grant) saved IFF by
  LD A,I, and a frame interrupt during it left the interrupts off for good: seconds into playing
  `ticks` froze, every wait() fell to its loop budget, guard() gave up a cover GET still running and
  its late READY ended the next RUN_FUNC3_API (the first cover failed now and then, #FD). Now
  IRQ_OFF / IRQ_ON of ts.h (EI only after IRQ_START), `tests/test_irq.py` keeps __critical out. The
  debug line overran `line[]` with a long mirror name (since 1.4.0): the host cut to 20. Not checked:
  the ESP restart (F12 of the board resets the whole machine), Doom / ESPPLAY / Gopher on the new
  firmware. A cover fetch that fails keeps the placeholder for that track (as before).

- **1.6.0, async HTTP of the background GETs** (branch esp-async-http): Alex Korochinskiy's change of
  2026-12-08 (archive "1.5.0 + async HTTP", his commit: `src/zifi32.[ch]`, `tools/test_http_async.py`;
  his CHANGELOG, release/ SPG, .gitattributes and README build notes for Windows not taken). With the
  firmware 2026.12.08-xm-duration the stream and cover jobs (`net_job_*`) start by 0x30 and poll by
  0x31 (one command a pass of the main loop, as AUDIO_GET_VIS); guard() does not wait and zf_busy()
  is 0, so the spectrum, the player poll, stop / pause / volume / seek go on during the GET. A job
  past 120 s, or a POLL that fails, is CANCELled (ours: the worker would refuse the next START);
  an error byte of 1 is not READY (ours: the firmware gives it after a CANCEL). After a CANCEL the
  next START fails for up to 30 s (the other mirrors of that cover too: TF_NOBIG until a list
  fetch). Not converted: the list / search fetch (`net_fetch`,
  HTTP_GET, synchronous) and the cover ELF; both may now run while a worker job is pending (before,
  guard() waited for the GET). Older firmware: the HTTP_GET path of 1.5.0, unchanged. Checked:
  `make ztest` (7 tests of the async path on his ESP model + test_release). To check on the board:
  on 2026.12.06-ft the fallback (as 1.5.0); on 2026.12.08-xm-duration the bars and the keys during
  cover / stream GETs, a list fetch and a cover ELF run while a GET is pending, a GET past 120 s.
  Board (Mini G, 2026-12-09, our build of c056ba8, karabas-go #105): on 2026.12.06-ft list, sound,
  covers, bars, Ctrl+Right as 1.5.0; on 2026.12.08 the bars and the time go on through the stream and
  cover GETs (~13 draws a second with D, as 1.5.0), Ctrl+Right: sound in ~5 s, the cover a second
  later; pause / resume at once; T (a list fetch) right after Ctrl+Right: the list in ~14 s (the screen
  waits, synchronous as before), then the track plays with its cover. Gopher (karabas_gopher.spg):
  pages and the background XM fine; one XM run, the first after an Audius session, was silent with
  its time going on; not seen again in 3 runs (also Audius playing -> core reload -> Gopher). Not
  checked: a GET past 120 s, Doom, ESPPLAY.

## Open

- After an ESP restart (F12) the cover ELF is gone and the covers fail until the SPG starts again.
  Not worth a fix (2026-12-06): in the player the ESP restarts only by a crash (panic, watchdog,
  brownout), and then the Wi-Fi is gone too (no autoconnect).
- The late STATUS of an abandoned GET (a patch of the ESP firmware, PR to Korochinskiy; to decide).
  On 2026.12.08-xm-duration the background GETs go through the async worker and leave STATUS
  alone; what follows still holds for the list fetch (HTTP_GET) and for the older firmware.
  The helper task of the ESP runs the network GETs and RUN_FUNC3_API one after the other; while a GET
  runs the dispatcher takes the next command (set_status(BUSY) frees `is_busy`), queues it and writes
  BUSY; the GET's set_status(READY) at its end then replaces that STATUS, and the Z80 takes it for
  the end of a command not yet begun (the #FD covers of 1.5.0 before the IRQ fix). BREAK does not
  stop a GET (a stub). Since the IRQ fix the client waits for the GET up to 120 s (guard), so only a
  longer GET (or another client) hits it. Choices:
  1. (proposed) the ESP numbers the commands it takes; a network GET that ends after a newer command
     was taken does not write STATUS (a diagnostic counter instead); the queued command then writes
     its own. No client change; only the network GETs, so Doom's nested ELF / WAD commands keep their
     behaviour. The object of the abandoned GET stays in the ESP (as now).
  2. the ESP refuses commands while a network GET runs: the refusal overwrites the GET's BUSY,
     Gopher / ESPPLAY may send commands during a GET today, the clients must retry. Not advised.
  3. BREAK aborts the GET (the HTTP read loop of the ESP stops, frees the object, writes STATUS;
     the client sends BREAK when it gives up and waits for that STATUS): the cleanest, most work on
     both sides; the way to a key that cancels a load.
  4. nothing in the firmware (the client already waits).
  Check after the patch: Audius, Doom, ESPPLAY, Gopher on the board.
- A cover the ESP took (status 6) but could not write (a nonzero result after the ACK) still leaves
  `handoff_diag.result` set: the next FIFO fault then releases the bus for good (his policy; a refused
  cover before the grant no longer does, `test_refused_cover_keeps_fifo_recovery`).
- A deterministic coprocessor fault (none known on the real FT812) would keep the release redrawing
  once a second with the keys waiting.
- 320 kbit/s on a weak Wi-Fi (the bench radio dipped to 5..8 KB/s, 40 KB/s needed; HTTP_GET ran at
  ~12 KB/s on the bench): the sound starts ~30 s after Enter.
- Playlists (heavy JSON: 10 trending playlists = 405 KB).
- Seek by the Xing TOC instead of the linear byte (a VBR file of another source).
- The time during a background GET goes by the frames: AUDIO_GET_STATE is not a sideband in
  2026.12.06-ft (only AUDIO_GET_VIS is).
