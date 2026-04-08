# THE EAR

Interactive embedded audio installation for ESP32. The device records short voice fragments to microSD and plays them back in random order, avoiding immediate repeats. It is designed as a small autonomous object for long-running public installation use.

## What it does

- Hold `RECORD` to capture a voice fragment to `/sdcard`
- Press `PLAY` to hear a random previous recording
- Hold `DELETE` for 3 seconds to wipe all stored recordings
- Skip immediate repeats when multiple recordings exist
- Discard recordings shorter than 1 second
- Recover from rare stalls with the ESP-IDF task watchdog

## Current repository status

This repository contains a working baseline that:

- builds successfully with ESP-IDF + ESP-ADF
- uses a shared app config in `main/app_config.h`
- stores recordings as WAV files on microSD
- has hardened pipeline startup / teardown compared to the earlier prototype

The next planned step is a careful modular split of `main/main.c`. A stable pre-refactor snapshot has been preserved in git before that work starts.

## Hardware profile currently checked into the repo

- Board profile: `ESP-LyraT v4.3`
- Codec path used by the firmware: `ES8388`
- Storage: microSD card mounted as `/sdcard`
- Buttons:
  - `GPIO36` – record while held
  - `GPIO23` – play random recording
  - `GPIO19` – delete all recordings after a 3 second hold

Important: older notes described this project as `ESP32-A1S + AC101`, but the checked-in firmware and configuration currently target the ESP-ADF `ESP-LyraT v4.3` profile with `ES8388`. Treat the repo configuration as the source of truth unless and until the hardware profile is explicitly changed.

Current investigation note: in the local ESP-ADF version used for this project, `lyrat_v4_3` already maps I2C/I2S pins to the A1S-style wiring (`SDA=33`, `SCL=32`, `BCK=27`, `WS=25`, `DOUT=26`, `DIN=35`). The most suspicious remaining board-level default is the codec input path: `AUDIO_CODEC_DEFAULT_CONFIG()` in the ADF board definition uses `AUDIO_HAL_ADC_INPUT_LINE2`.

## Audio format

- Sample rate: `16000 Hz`
- Bit depth: `16-bit`
- Channels: `stereo`
- Container: WAV (RIFF)

## Project structure

- `main/main.c` – current application entry point, state machine, GPIO polling, pipeline lifecycle
- `main/storage.c` / `main/storage.h` – SD scanning, filename generation, random selection, delete-all logic
- `main/app_config.h` – central pins, timing, audio format and path-size constants
- `sdkconfig.defaults` – board selection defaults for ESP-IDF / ESP-ADF
- `TECHNICAL_OVERVIEW.md` – deeper architecture and lifecycle notes
- `DEVELOPMENT_NOTES.md` – lessons learned, failure modes and recovery decisions

## Requirements

- ESP-IDF 5.x
- ESP-ADF installed and `ADF_PATH` exported
- A shell helper such as `get_idf` that sets up the ESP-IDF environment and exposes `idf.py`

## Build

```bash
get_idf
cd ~/esp/the_ear
idf.py build
```

## Flash and monitor

```bash
get_idf
cd ~/esp/the_ear
idf.py -p /dev/cu.usbserial-0001 flash monitor
```

Replace `/dev/cu.usbserial-0001` with your actual serial device. On macOS you can inspect available ports with `ls /dev/cu.*`.

## Runtime behavior

### Recording

- Press and hold `RECORD`
- Recording starts immediately
- Releasing the button stops the pipeline and finalizes the WAV file
- Recordings shorter than 1 second are deleted automatically

### Playback

- Press `PLAY` while idle
- A random `.wav` file is selected from `/sdcard`
- If more than one file exists, the device tries not to replay the most recently played file

### Delete all

- Hold `DELETE` while idle
- After 3 seconds, all `.wav` files on `/sdcard` are removed

## Documentation

- [README.md](README.md) – quick start and project status
- [TECHNICAL_OVERVIEW.md](TECHNICAL_OVERVIEW.md) – architecture, state machine and pipeline flow
- [DEVELOPMENT_NOTES.md](DEVELOPMENT_NOTES.md) – debugging history and design tradeoffs
- [The Ooho - Technical.md](The%20Ooho%20-%20Technical.md) – project-context notes

## Known limitations

- The current firmware still keeps most orchestration inside `main/main.c`
- Playback completion is still polled from the main loop rather than being fully event-driven
- The checked-in board profile and the physical wiring should be re-verified before deploying to custom hardware
- Ai-Thinker ESP32-A1S noise investigation is still in progress; see `RESEARCH_LOG.md` for the current experiment matrix

## Next steps

- Split `main/main.c` into smaller modules without changing behavior
- Move toward a single explicit hardware-profile document
- Improve event-driven playback completion handling
- Add more explicit SD / codec error reporting for installation use
