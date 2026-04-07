## THE EAR – Development Notes

### Overview

This document summarizes the main issues encountered during the development of **THE EAR** and how they were resolved. It complements `TECHNICAL_OVERVIEW.md` with a more “post‑mortem” view focused on problems and lessons learned.

---

### 1. Audio Format Mismatches and White Noise

**Symptoms**

- Playback produced white noise or heavily distorted audio instead of the recorded signal.

**Root Cause**

- The ES8388 codec, the I2S peripheral, and the ADF elements (`i2s_stream`, `wav_encoder`, `wav_decoder`) were not always configured to the same audio format.
- In some iterations, the sample rate / bit depth / channel count were only set on part of the chain, leaving other elements at their defaults.

**Resolution**

- Introduced a single set of audio format constants:
  - `SAMPLE_RATE = 16000`
  - `BITS = 16`
  - `CHANNELS = 2`
- Explicitly applied these settings to:
  - Codec configuration (via `audio_hal` and ES8388 registers)
  - I2S stream configuration
  - WAV encoder/decoder (`audio_element_info_t`)
- After unifying the format across the entire pipeline, the signal path became stable and the white noise issues disappeared.

**Lesson**

- In audio pipelines, all components (codec, I2S, encoders/decoders, file headers) must agree on the exact format. Hidden defaults are dangerous.

---

### 2. Corrupted WAV Files Due to Improper Pipeline Shutdown

**Symptoms**

- Some recorded files would not play back correctly.
- WAV headers or file sizes were invalid, leading to decoder errors.

**Root Cause**

- The recording pipeline was being stopped too abruptly:
  - Insufficient time for the WAV encoder to flush internal buffers.
  - Incomplete updates of the WAV header and file size on the SD card.

**Resolution**

- Implemented a careful shutdown sequence in `stop_recording()`:
  - Stop the I2S element first to stop incoming samples.
  - Wait for a short, fixed period to allow internal buffers to flush.
  - Cleanly terminate the pipeline:
    - `audio_pipeline_stop()`
    - `audio_pipeline_wait_for_stop()`
    - `audio_pipeline_terminate()`
    - Unregister and deinit all elements.
  - Add an extra delay to give the filesystem time to complete the write.
- Added a minimum recording duration (`MIN_RECORDING_MS = 1000`):
  - Any recording shorter than this threshold is deleted to avoid storing extremely short, often useless fragments.

**Lesson**

- Encoders and filesystems need time to finalize data and headers. Always provide a graceful shutdown path for pipelines and avoid “hard” stops.

---

### 3. Over‑Ambitious Refactoring and Return to a Known‑Good Baseline

**Symptoms**

- After a large refactor (splitting code into more modules, changing architecture and logic at once), the system became unstable:
  - Intermittent panics.
  - Unpredictable behavior during record/playback cycles.

**Root Cause**

- Too many changes applied at once:
  - Architectural restructuring.
  - Logic changes.
  - Audio configuration tweaks.
- Audio pipelines and board support code have subtle dependencies; breaking them is easy when refactoring aggressively.

**Resolution**

- Rolled back to a known‑good commit (a stable working version).
- Reintroduced new functionality in small, isolated steps (e.g., adding the task watchdog) instead of large, cross‑cutting refactors.

**Lesson**

- For embedded audio systems, prefer incremental changes over big‑bang refactors. Always keep a stable baseline you can return to.

---

### 4. Gain, Noise, and Clipping

**Symptoms**

- Recordings were either too quiet or, when gain was increased, noisy and clipped.

**Root Cause**

- Misunderstanding the interaction between:
  - `audio_hal_set_volume()`
  - ES8388 analog gain registers (microphone gain and DAC levels)
- Pushing gain too high led to:
  - Analog front‑end saturation.
  - Amplified background noise.

**Resolution**

- Tuned safe, practical gain settings:
  - Microphone: `MIC_GAIN_12DB` – good compromise between level and noise.
  - DAC: +3 dB via `ES8388_DACCONTROL24/25` registers.
  - System volume: `audio_hal_set_volume(..., 100)`.
- Avoided extreme gain values where the sound became unpleasant or unstable.

**Lesson**

- Treat codec gain as an analog system. Moderate, well‑characterized gain settings are better than chasing maximum loudness.

---

### 5. Hangs and the Need for a Watchdog

**Symptoms**

- In rare cases, the device stopped responding to button presses and remained “frozen” until manually reset.

**Root Cause**

- Potential blocking conditions in:
  - Filesystem operations (SD card issues).
  - Audio pipeline error states.
  - Edge‑case logic paths in the main loop.
- Some of these scenarios were difficult to reproduce reliably during development.

**Resolution**

- Enabled the ESP‑IDF task watchdog:
  - Timeout: 10 seconds.
  - Main application task registered with the watchdog.
  - The main loop resets the watchdog on each iteration.
- If the loop stalls for more than 10 seconds, the watchdog triggers a reset, bringing the system back to a known state.

**Lesson**

- For long‑running installations, a watchdog is essential. It is a safety net for rare, hard‑to‑reproduce hangs.

---

### 6. SD Card and Filesystem Edge Cases

**Symptoms**

- During development:
  - Occasional “phantom” files.
  - Inconsistent delete behavior and rare access errors when experimenting with deletion logic.

**Root Cause**

- Early versions manipulated directory entries while iterating them (deleting files during `readdir()` loops).
- Lack of dedicated storage abstractions led to ad‑hoc filesystem code scattered in the main logic.

**Resolution**

- Introduced a dedicated `storage` module to centralize SD card operations.
- Improved logging and error reporting when `/sdcard` cannot be opened or scanned.
- Planned improvements:
  - Always separate directory scanning from deletion (collect file names first, then remove them).
  - Add clearer user‑visible signals (LEDs/sounds) when SD card errors are detected.

**Lesson**

- Filesystem operations, especially deletes, should be encapsulated and handled carefully. Avoid modifying directory contents while iterating over them.

---

### 7. General Architectural Lessons

- Keep the main loop simple and predictable:
  - Poll buttons, manage states, and delegate heavy work to well‑defined modules (audio, storage).
- Prefer small, focused modules:
  - `main` for orchestration.
  - `storage` for SD and file management.
  - Audio pipeline setup/teardown in clearly separated functions.
- Always keep at least one stable, well‑tested version in version control to fall back to when experiments go wrong.

