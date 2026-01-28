/**
 * Storage utilities for THE EAR.
 *
 * Responsible for:
 *  - scanning WAV files on /sdcard
 *  - generating new file names
 *  - picking a random WAV file to play
 *  - deleting all WAV files
 */

#pragma once

#include <stdbool.h>
#include <stddef.h>

/**
 * Initialize internal counters based on existing files.
 * Should be called once after SD card is mounted.
 */
void storage_init_file_counter(void);

/**
 * Generate next recording file path into the provided buffer.
 * Path will look like: /sdcard/ear_0001.wav
 */
void storage_get_next_recording_path(char *filepath, size_t max_len);

/**
 * Pick a random WAV file path for playback.
 * Returns true on success, false if no files found.
 */
bool storage_get_random_wav(char *filepath, size_t max_len);

/**
 * Delete all WAV files from /sdcard and reset counters.
 */
void storage_delete_all_wav(void);

