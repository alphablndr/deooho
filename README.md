# THE EAR – Interactive Audio Installation

Embedded audio project for an ESP32 audio board using the ESP-ADF board support package currently configured in this repository. The firmware records short voice fragments to SD card and plays them back in random order with no immediate repeats.

## Hardware

- Current repository board config: `ESP-LyraT v4.3`
- Current codec path used by the firmware: `ES8388`
- Storage: microSD card (FAT/FAT32), mounted as `/sdcard`
- Buttons (GPIO):
  - Record: `GPIO36` – hold to record
  - Play: `GPIO23` – short press to play a random recording
  - Delete: `GPIO19` – long press (3 s) to delete all recordings

## Current hardware truth

The repository was previously documented as `ESP32-A1S + AC101`, but the checked-in firmware and config currently target the ESP-ADF `ESP-LyraT v4.3` board profile with the `ES8388` codec:

- [sdkconfig.defaults](/Users/menemene/esp/the_ear/sdkconfig.defaults) enables `CONFIG_ESP_LYRAT_V4_3_BOARD=y`
- [main/main.c](/Users/menemene/esp/the_ear/main/main.c) configures the codec through `es8388.h`

If you are deploying to different hardware, update the board/profile configuration first instead of trusting older notes blindly.

## Project structure (high level)

- `main/main.c` – application entry point and all current logic (record, playback, delete, state machine)
- `CMakeLists.txt` – project build configuration
- `sdkconfig` / `sdkconfig.defaults` – ESP-IDF configuration
- `managed_components/` – ESP-IDF/ADF managed components (auto-generated, not edited by hand)

## Requirements

- ESP-IDF (recommended 5.x, matching version you use in other projects)
- ESP-ADF installed and `ADF_PATH` set correctly
- A working `get_idf` (or similar) helper that:
  - sets `IDF_PATH`
  - sources `export.sh`
  - makes `idf.py` available in your shell

## Building and flashing

From a fresh terminal:

```bash
# 1. Setup ESP-IDF environment (your helper)
get_idf

# 2. Go to project directory
cd ~/esp/the_ear

# 3. Build, flash and open serial monitor
idf.py -p /dev/cu.usbserial-0001 flash monitor
```

If your serial port is different, change the `-p` value accordingly (check with `ls /dev/cu.*` on macOS).

## Usage

- **Record**:
  - Hold the Record button (`GPIO36`) to start recording.
  - Recording starts immediately; minimum duration is 1 second.
  - Releasing the button stops recording and saves a WAV file to `/sdcard` with a name like `ear_0001.wav`.
- **Playback**:
  - Short press Play (`GPIO23`) when idle.
  - The device selects a random `.wav` file from `/sdcard`, avoiding immediate repeats when possible.
- **Delete all recordings**:
  - Hold Delete (`GPIO19`) for 3 seconds while idle.
  - All `.wav` files on `/sdcard` are removed.

## Audio format

- Sample rate: `16000 Hz`
- Bit depth: `16-bit`
- Channels: `stereo`
- File format: standard WAV

## Future improvements (planned)

This repository is being refactored step by step to look like a production-quality project:

- Split `main.c` into focused modules:
  - audio recording
  - audio playback
  - storage (SD card and file management)
  - buttons and state machine
- Central configuration (`app_config.h`) for pins, timing and audio format
- One explicit hardware profile document that matches `sdkconfig`, codec driver usage and wiring
- Better logging and error handling
- Architecture documentation (`ARCHITECTURE.md`)
