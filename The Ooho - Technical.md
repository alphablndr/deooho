---
date: "2026-03-13"
tags:
  - project
  - hardware
  - ooho
status: in-progress
tools:
  - ESP32
  - ES8388
  - ESP-IDF
  - ESP-ADF
---

# The Ooho — Technical Overview

## What it is

Self-contained audio device that records short voice fragments to microSD and plays them back in random order. Built for long-running interactive installations. The physical form is an ear mounted in public urban space with record/play buttons — anonymously collects and plays back strangers' whispered voices.

## Hardware

- **MCU**: ESP32 (ESP32-A1S Audio Kit v2.2)
- **Audio codec**: ES8388 (I2S + I2C)
- **Storage**: microSD (FAT/FAT32), mounted as `/sdcard`
- **Buttons**:
  - `RECORD` — GPIO36, hold to record
  - `PLAY` — GPIO23, press to play random recording
  - `DELETE` — GPIO19, long press 3s to wipe all recordings

## Audio format

16kHz / 16bit / stereo / WAV (RIFF)

## Signal path

**Recording:** ES8388 ADC → I2S → `i2s_stream` (reader) → `wav_encoder` → `fatfs_stream` (writer → SD)

**Playback:** `fatfs_stream` (reader) → `wav_decoder` → `i2s_stream` (writer) → ES8388 DAC → output

## Software architecture

Three files: `main.c` (state machine, buttons, pipelines), `storage.c/.h` (SD operations, file naming, random selection).

### State machine

```
STATE_IDLE → press RECORD → STATE_RECORDING
STATE_IDLE → press PLAY → STATE_PLAYING
STATE_RECORDING → release RECORD → STATE_IDLE
STATE_PLAYING → playback ends → STATE_IDLE
```

### Storage logic

- Files named `ear_0001.wav`, `ear_0002.wav`, etc (monotonic counter)
- Random playback avoids repeating last played file (up to 10 attempts)
- Bulk delete wipes all `.wav` and resets counter
- Min recording duration: 1000ms (shorter recordings auto-deleted)

### Reliability

Task watchdog (10s timeout) resets device if main loop stalls. Essential for installations.

## Development lessons

1. **Audio format mismatches → white noise.** All pipeline components must agree on exact format. Hidden defaults are dangerous
2. **Corrupted WAV from hard pipeline stops.** Need graceful shutdown: stop I2S first, wait for buffer flush, then terminate pipeline, then wait for SD write
3. **Big refactors break everything.** Rolled back to known-good commit, reintroduced changes incrementally. Embedded audio has subtle dependencies
4. **Gain/noise/clipping tradeoff.** MIC_GAIN_12DB is the sweet spot. Treat codec gain as analog system, don't chase max loudness
5. **Rare hangs → watchdog essential.** SD card issues and pipeline edge cases cause hard-to-reproduce freezes
6. **Filesystem gotchas.** Never delete files while iterating directory. Separate scan from delete. Centralize in storage module

## Build

ESP-IDF 5.x + ESP-ADF. `idf.py -p <port> flash monitor`

## Links

- [[The Ooho]] — project hub / concept
- [[ArtScience]] — study context
