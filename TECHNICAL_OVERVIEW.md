## THE EAR – Technical Overview

### Purpose

**THE EAR** is a self‑contained audio device built on an ESP32 audio board using the ESP-ADF board support package currently configured in this repository. At the moment, the checked-in config targets **ESP-LyraT v4.3** with the **ES8388** codec path. It records short audio fragments to a microSD card and plays them back in random order, avoiding immediate repeats. The system is designed for long‑running interactive installations and includes a task watchdog for robustness.

### Hardware

- **MCU**: ESP32
- **Board profile in repo**: ESP-ADF `ESP-LyraT v4.3`
- **Audio codec path in code**: ES8388 (I2S + I2C control)
- **Storage**: microSD card (FAT/FAT32), mounted as `/sdcard`
- **Buttons**:
  - `RECORD` – `GPIO36` (input‑only with external pull‑up on the board), hold to record
  - `PLAY` – `GPIO23`, short press to play a random recording
  - `DELETE` – `GPIO19`, long press (3 s) to delete all recordings

### Audio Format and Signal Path

- **Format**:
  - Sample rate: `16 000 Hz`
  - Bit depth: `16 bit`
  - Channels: `2` (stereo)
  - Container: standard WAV (RIFF)
- **Recording pipeline**:
  1. ES8388 ADC → I2S peripheral
  2. `i2s_stream` (reader)
  3. `wav_encoder`
  4. `fatfs_stream` (writer → file on `/sdcard`)
- **Playback pipeline**:
  1. `fatfs_stream` (reader from `/sdcard`)
  2. `wav_decoder`
  3. `i2s_stream` (writer)
  4. ES8388 DAC → line / headphone outputs

All elements (codec, I2S, WAV encoder/decoder) are configured to the same format using:

- `SAMPLE_RATE = 16000`
- `BITS = 16`
- `CHANNELS = 2`

### Software Architecture

#### Components

- `main/main.c`
  - Application entry point (`app_main`)
  - Hardware and peripheral initialization
  - Button polling and debouncing by simple edge detection
  - State machine for recording, playback, and delete operations
  - Creation and teardown of audio pipelines
  - Task watchdog initialization and periodic reset
- `main/storage.c`, `main/storage.h`
  - Scanning WAV files on `/sdcard`
  - Maintaining a monotonically increasing file counter
  - Generating new recording file names (`/sdcard/ear_NNNN.wav`)
  - Selecting a random WAV file for playback, avoiding the immediately last played file
  - Deleting all WAV files from `/sdcard`
- `main/CMakeLists.txt`
  - ESP‑IDF component definition for `main` and `storage`

#### Application State Machine

```c
typedef enum {
    STATE_IDLE,
    STATE_RECORDING,
    STATE_PLAYING
} app_state_t;
```

- **`STATE_IDLE`**
  - No active recording or playback
  - User actions:
    - Press `RECORD` → transition to `STATE_RECORDING`
    - Press `PLAY` → transition to `STATE_PLAYING`
    - Long‑press `DELETE` (3 s) → delete all recordings
- **`STATE_RECORDING`**
  - Active recording pipeline running
  - User actions:
    - Release `RECORD` → stop recording, flush pipeline, and save or discard file depending on duration
- **`STATE_PLAYING`**
  - Active playback pipeline running
  - Automatically returns to `STATE_IDLE` when playback finishes or is stopped

Transitions are handled in the main loop based on button edge detection and pipeline state.

### Button Handling

Buttons are polled periodically in the main task loop (every 50 ms):

- The current GPIO level is compared with the previous level to detect edges.
- **Record (`GPIO36`)**:
  - Rising edge (1 → 0 depending on wiring) starts recording via `start_recording()`.
  - Opposite edge stops recording via `stop_recording()`.
- **Play (`GPIO23`)**:
  - Edge in `STATE_IDLE` starts playback via `start_playback()`.
- **Delete (`GPIO19`)**:
  - On press, the current time is stored.
  - If held in `STATE_IDLE` for at least `DELETE_HOLD_TIME_MS = 3000` ms, `storage_delete_all_wav()` is called.
  - If released before the threshold, delete is cancelled.

### Storage Management

The storage module abstracts file operations on `/sdcard`:

- **Initialization**
  - `storage_init_file_counter()` scans `/sdcard` for `.wav`/`.WAV` files.
  - It extracts numeric suffixes from names like `ear_0001.wav` to determine the highest existing index.
  - An internal counter `s_file_counter` is initialized to this maximum value.
- **New recording path**
  - `storage_get_next_recording_path()` increments `s_file_counter` and formats the next path:
    - `/sdcard/ear_%04d.wav`
- **Random playback selection**
  - `storage_get_random_wav()`:
    - Counts all `.wav`/`.WAV` files on `/sdcard`.
    - Attempts up to 10 times to pick a random file that is different from the last played file (tracked in `s_last_played`) when more than one file exists.
    - On success, returns the full path and updates `s_last_played`.
    - If no suitable different file is found after several attempts, it falls back to the first found WAV file.
- **Bulk delete**
  - `storage_delete_all_wav()` repeatedly scans `/sdcard` and deletes one matching WAV file at a time.
  - This avoids deleting directory entries directly inside the `readdir()` iteration.
  - After cleanup, it resets the file counter and the last-played cache.

### Recording and Playback Lifecycle

#### Recording

1. `start_recording()` is called from the main loop when the `RECORD` button is pressed in `STATE_IDLE`.
2. A new file path is requested from `storage_get_next_recording_path()`.
3. The codec is switched to encode mode (`AUDIO_HAL_CODEC_MODE_ENCODE`).
4. An audio pipeline is created and configured:
   - `i2s_stream` (reader) → `wav_encoder` → `fatfs_stream` (writer).
   - Audio element info (sample rate, bits, channels) is set on encoder and FATFS elements.
5. The target file URI is set on `fatfs_stream`, and the pipeline is started with a short startup delay.
6. On button release, `stop_recording()`:
   - Stops the I2S element to stop incoming samples.
   - Waits to allow internal buffers to flush.
   - Calls `destroy_pipeline()` to cleanly tear down and deinitialize all elements.
   - Adds an extra delay to ensure SD write completion.
   - Computes the recording duration; if it is shorter than `MIN_RECORDING_MS = 1000`, the file is removed, otherwise it is kept.

#### Playback

1. `start_playback()` is called from the main loop when `PLAY` is pressed in `STATE_IDLE`.
2. `storage_get_random_wav()` selects a file; if no files are found, the function returns early.
3. The codec is switched to decode mode (`AUDIO_HAL_CODEC_MODE_DECODE`).
4. An audio pipeline is created and configured:
   - `fatfs_stream` (reader) → `wav_decoder` → `i2s_stream` (writer).
5. The file URI is set on `fatfs_stream`, and the pipeline is started.
6. In the main loop, the application periodically checks the state of the I2S element:
   - When it transitions to a finished/stopped state, `destroy_pipeline()` is called and the state returns to `STATE_IDLE`.

### Reliability and Watchdog

To ensure long‑term stability in installation scenarios, the project uses the ESP‑IDF task watchdog:

- **Configuration**
  - Timeout: `10 000 ms`
  - The main application task is registered with the watchdog.
- **Operation**
  - Each iteration of the main loop ends with `esp_task_wdt_reset()`.
  - If the loop stalls for more than 10 seconds (due to a blocking call, SD error, codec issue, etc.), the watchdog triggers a reset and optionally a panic trace.

This mechanism prevents the device from remaining permanently unresponsive.

### Build and Environment

- **Frameworks**:
  - ESP‑IDF 5.x (recommended)
  - ESP‑ADF (Audio Development Framework)
- **Board selection currently checked into the repo**:
  - `CONFIG_ESP_LYRAT_V4_3_BOARD=y` in [sdkconfig.defaults](/Users/menemene/esp/the_ear/sdkconfig.defaults)
- **Component definition**:
  - The `main` component consists of `main.c` and `storage.c`, with headers included from the `main` directory.
- **Typical build/flash sequence**:
  - Initialize the ESP‑IDF environment (e.g. via `get_idf` helper).
  - Change to the project directory.
  - Run `idf.py -p <serial_port> flash monitor`.
