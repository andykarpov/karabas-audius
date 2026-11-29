# CLAUDE.md

This file provides guidance to Claude Code (claude.ai/code) when working with code in this repository.

## Overview

An Audius client for TS-Conf: SPG, UI on the FT812, network and sound on the ESP32-S3 (ZiFi32,
the Korochinskiy firmware shipped in karabas-go `firmware/esp32-s3`). The plan, the API facts
(Ф0) and what the ESP firmware gives are in `docs/PLAN.md`; keep it current.

## Rules

- One branch and one PR per phase of the plan.
- UI frames: shown to the user and approved before the merge.
- Emulator checks with emu-shot (unreal-ng), never on the user display.
- No change of the ESP firmware in v1; what needs one goes to the "Later" list of the plan.
- Stream URLs of Audius are signed: resolve them at play time (`/v1/tracks/{id}/stream`).
- Sibling projects to reuse: `../ftview-wmf` (C / SDCC, FT812 SDK, Z80 test model),
  `../espplay-wmf` (ESP audio protocol).
