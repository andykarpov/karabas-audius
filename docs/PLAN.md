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

Later, a PR to the ESP firmware (Korochinskiy, in Russian; tslabs): a finite URL mode (the end of
the body = END, no reconnect), a start offset (Range, after the ID3v2 tag: seek), a bigger
pre-buffer for 320 kbit/s. Watch the app size (1,893,424 B of 0x1F0000).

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
- **Ф2 ESP client + JSON**: ESP probe, Wi-Fi state (a "no Wi-Fi" screen), HTTP_GET into a memory
  object, read by pages; a streaming JSON scanner on the Z80 that keeps fixed records (id, title,
  artist, duration, artwork URL, flags). Host tests with the saved Audius JSON (Z80 model as in
  ftview-wmf `test/tsmodel.py`). UTF-8 -> the font (Cyrillic, emoji -> `?`).
- **Ф3 UI frames** (user approval): track list (trending / search), now playing (cover, title,
  artist, progress, volume), status line; keys; a font with Cyrillic in RAM_G (`CMD_SETFONT2`).
- **Ф4 playback**: AUDIO_URL with `/v1/tracks/{id}/stream`, the end by duration, next / previous,
  pause, volume, errors (gated, unavailable, network).
- **Ф5 covers**: HTTP_GET of the JPEG -> RAM_G (`CMD_LOADIMAGE`), 480 for now playing, 150 thumbs
  in the list, RAM_G budget, null artwork / mirrors.
- **Ф6 more of Audius**: search text input, genres, trending by time / genre, a user page by
  handle, playlists; check which endpoints work without auth (no OAuth in v1).
- **Ф7 release 1.0**: board check (Mini G), Audius API terms and brand rules checked, README
  en / ru, karabas-go `software/`.

## Open

- Audius API terms / brand rules, `app_name` vs an API key (before a release).
- 320 kbit/s on a weak Wi-Fi (the bench radio dipped to 5..8 KB/s, 40 KB/s needed).
- Z80 RAM for 64 KB of JSON: read the memory object in pages, keep only the records.
