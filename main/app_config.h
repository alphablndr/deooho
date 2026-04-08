#pragma once

#include "driver/gpio.h"

// Board wiring used by the current firmware profile.
#define APP_BTN_RECORD_GPIO          GPIO_NUM_36
#define APP_BTN_PLAY_GPIO            GPIO_NUM_23
#define APP_BTN_DELETE_GPIO          GPIO_NUM_19

// Audio format shared across codec, I2S and WAV pipeline elements.
#define APP_SAMPLE_RATE              16000
#define APP_BITS_PER_SAMPLE          16
#define APP_CHANNEL_COUNT            2

// Passive ES8388 register logging used for debugging.
#define APP_CODEC_LOG_REG_DUMP       1

// Interaction timing.
#define APP_MIN_RECORDING_MS         1000
#define APP_DELETE_HOLD_TIME_MS      3000
#define APP_MAIN_LOOP_DELAY_MS       50
#define APP_RECORD_CODEC_SETTLE_DELAY_MS 200
#define APP_RECORD_TAIL_MS           500
#define APP_STARTUP_RECORD_WARMUP_MS 600
#define APP_RECORD_STARTUP_DELAY_MS  100
#define APP_RECORD_FLUSH_DELAY_MS    200
#define APP_RECORD_SD_SYNC_DELAY_MS  100
#define APP_PLAYBACK_START_DELAY_MS  50

// Path sizing.
#define APP_MAX_FILEPATH_LEN         128
