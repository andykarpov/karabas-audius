# karabas-audius

[Русский](README.ru.md)

An unofficial [Audius](https://audius.co) music client for TS-Conf (ZX Spectrum). It is an SPG
application:
- the picture comes from the FT812 (640x480); the album covers are decoded by the ESP (a small ELF
  module of the app) or, with an older ESP firmware, by the FT812;
- the network and the sound come from the ESP32-S3 with the ZiFi32 firmware.

What it does:
- shows trending tracks for the week, the month or all time, also by genre;
- searches tracks (Latin and Cyrillic);
- shows an artist's tracks;
- streams a track, with pause, volume and next / previous;
- shows a spectrum analyzer of the sound under the cover.

Not affiliated with or endorsed by Audius. Licence: MIT.

## What it needs

- **Board:** Karabas Mini G with the TS-Conf core of 2026-11-26 or newer (the ESP_CS completion latch:
  the ESP writes the covers into the FT812 over the bus the Z80 hands over, as Doom does). A ZX
  Evolution with VDAC2 (FT812) and ZiFi32: tested by Alex Korochinskiy.
- **ESP32-S3 firmware:** ZiFi32 with the audio stream player. Use the build in `firmware/esp32-s3/` of
  [karabas-go](https://github.com/andykarpov/karabas-go) from 2026-11-30 or newer (`docs/howto.md` there
  explains how to flash it). Older builds have two problems:
  - some Audius hosts do not open: Google Trust Services certificates;
  - nothing loads while a track plays.

  Seek (Left / Right) needs the build with `AUDIO_URL_FILE` (the third build of 2026-11-30 or newer);
  with an older one the tracks play as before and the seek buttons are grey. The spectrum analyzer
  needs the build of 2026-12-02 or newer (`AUDIO_GET_VIS`); with an older one there is no analyzer.
  The build of 2026-12-06 or newer (release 2026.12.06-ft of Alex Korochinskiy) decodes the covers on
  the ESP and keeps the analyzer going while a list or a cover loads; with an older one the FT812
  decodes the covers and the bars fall while something loads. The build 2026.12.08-xm-duration (Alex
  Korochinskiy) loads the stream addresses and the covers in the background (async HTTP): the
  analyzer and the keys (pause, volume, seek) work while they load; the list and the search still
  load as before.
- **Wi-Fi:** the app joins the network of `/zifi/gopher.ini` on SD card #1 or #2: section `[zifi32]`,
  keys `ssid=` and `password=`. The Gopher browser of karabas-go writes this file (F9 there). Without
  it, the app reads `/zifi/ZIFI.INI` of the ESP8266 ZiFi.

## Install

1. Copy `karabas_audius.spg` from the [releases](https://github.com/andykarpov/karabas-audius/releases)
   to the SD card.
2. Start it from Wild Commander.

## Keys

| Key | Action |
|---|---|
| F1 / F2 / F3 | tabs: trending, search, genres |
| Up / Down, PgUp / PgDn | move in a list; the next 20 tracks load at its end |
| Enter | play the track (genres: open the genre) |
| Tab | the list / the playing screen |
| Space | pause |
| Left / Right | 10 s back / on (Shift: a minute) |
| Home | to the start of the track |
| Ctrl + Left / Right | previous / next track |
| + / − | volume |
| S | stop |
| T | the period of the trending: week, month, all time |
| A | the tracks of the artist of the track at the cursor |
| Esc | back (artist → list, genre → genres, playing screen → list) |
| R | load the list again |
| D | a diagnostic line at the top (ESP and cover status) |
| F5 | start the FT812 picture again (the sound goes on) |

In the search field the letters type. **Ins** switches between Russian and Latin, **Enter** searches,
**Down** moves to the results.

Commands also work in the Russian layout (the same keys).

## How it works

- **Requests.** The app asks `discoveryprovider.audius.co/v1` with `app_name=karabas-audius`; no account
  and no API key are needed. The ESP fetches each response, and the Z80 parses the JSON in pieces as
  they come.
- **Covers.**
  - The JPEG of 480x480 stays in the memory of the ESP; the ELF module of the app (`esp-asset/`, the
    JPEG decoder of the ROM of the ESP32-S3) decodes it there and writes the picture into the FT812
    while the Z80 has handed the SPI bus over. With an older firmware the Z80 sends the JPEG to the
    FT812 (`CMD_LOADIMAGE`).
  - Only the track you play (Enter, or the next one of its list) gets its cover: on the playing
    screen and in the side panel. The list has none, so browsing never waits for the network.
  - The JPEGs come from the node of the track or from its mirrors, whichever answers.
  - The app remembers which hosts work.
  - Covers are kept in RAM for the session only, and are gone when the app ends.
- **Sound.** The ESP plays the MP3 stream of the track, about 30 s after Enter on a slow network.
- **Spectrum.** 16 bars from 40 Hz to 16 kHz (-48 .. 0 dB) under the cover, with caps that stay half
  a second. The ESP analyses its whole sound before the volume and gives the levels once a frame.
- **The picture is checked.** Every piece of the coprocessor list is read back from the FT812 before
  it is started (a wrong read is read again, up to five times); after five wrong reads, or a fault or
  a stop of the FT812, the list is dropped and the whole screen is drawn again; a frame with a fault
  is never shown. Each second the video registers are checked as well.

## Audius terms

By using this app you use the Audius API. Please read the
[Audius API Terms](https://audius.co/legal/api-terms) and the
[Audius Privacy Policy](https://audius.co/legal/privacy-policy). The music belongs to its artists.

## Building

- **Needs:** SDCC 4.2 and Python 3 (with Pillow for `make fonts`). The cover ELF of the ESP is kept
  built in `res/AUDIUS.ELF`; `make elf ESP_TC=<bin of Xtensa GCC 14.2.0>` builds it again from
  `esp-asset/` (14.2.0 gives the same bytes; another version is refused).
- `make` builds `build/audius.spg`; `make release` the same code by `tools/build.py`, with a manifest.
- `make test` runs the host tests; `make ztest` runs the linked Z80 code on a model of the FT812 and
  the ESP (`pip install z80==1.0.0`).
- More: [CLAUDE.md](CLAUDE.md) and [docs/PLAN.md](docs/PLAN.md), which also lists the findings of each phase.

## Licences

- The code: MIT ([LICENSE](LICENSE)).
- The fonts: bitmaps of Noto Sans (SIL OFL 1.1) and DejaVu Sans (Bitstream Vera licence), see
  [res/FONTS.md](res/FONTS.md).
- FatFs (`src/fatfs`): its own BSD-style licence.
